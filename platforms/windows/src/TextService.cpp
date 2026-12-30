#include "TextService.h"
#include "DisplayAttribute.h"

#include <algorithm>

namespace cangjie {

namespace {

constexpr int kPageSize = 9;

class CallbackEditSession final : public ITfEditSession {
public:
    explicit CallbackEditSession(std::function<HRESULT(TfEditCookie)> fn)
        : m_fn(std::move(fn)) {
        DllAddRef();
    }
    ~CallbackEditSession() {
        DllRelease();
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override {
        if (!ppvObj) return E_INVALIDARG;
        *ppvObj = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfEditSession)) {
            *ppvObj = static_cast<ITfEditSession*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    STDMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(m_refCount.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    STDMETHODIMP_(ULONG) Release() override {
        LONG ref = m_refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (ref == 0) {
            delete this;
        }
        return static_cast<ULONG>(ref);
    }

    STDMETHODIMP DoEditSession(TfEditCookie ec) override {
        return m_fn ? m_fn(ec) : S_OK;
    }

private:
    std::atomic<LONG> m_refCount{1};
    std::function<HRESULT(TfEditCookie)> m_fn;
};

const wchar_t* kRadicalTable[26] = {
    L"日", L"月", L"金", L"木", L"水", L"火", L"土", L"竹", L"戈", L"十",
    L"大", L"中", L"一", L"弓", L"人", L"心", L"手", L"口", L"尸", L"廿",
    L"山", L"女", L"田", L"難", L"卜", L"重",
};

} // namespace

CangJieTextService::CangJieTextService() {
    DllAddRef();
}

CangJieTextService::~CangJieTextService() {
    DllRelease();
}

// ── IUnknown ────────────────────────────────────────────────────────────────

STDMETHODIMP CangJieTextService::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_INVALIDARG;
    *ppvObj = nullptr;

    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ITfTextInputProcessor) ||
        IsEqualIID(riid, IID_ITfTextInputProcessorEx)) {
        *ppvObj = static_cast<ITfTextInputProcessorEx*>(this);
    } else if (IsEqualIID(riid, IID_ITfThreadMgrEventSink)) {
        *ppvObj = static_cast<ITfThreadMgrEventSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfKeyEventSink)) {
        *ppvObj = static_cast<ITfKeyEventSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfCompositionSink)) {
        *ppvObj = static_cast<ITfCompositionSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfTextEditSink)) {
        *ppvObj = static_cast<ITfTextEditSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfDisplayAttributeProvider)) {
        *ppvObj = static_cast<ITfDisplayAttributeProvider*>(this);
    } else {
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) CangJieTextService::AddRef() {
    return static_cast<ULONG>(m_refCount.fetch_add(1, std::memory_order_relaxed) + 1);
}

STDMETHODIMP_(ULONG) CangJieTextService::Release() {
    LONG ref = m_refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (ref == 0) {
        delete this;
    }
    return static_cast<ULONG>(ref);
}

// ── ITfTextInputProcessorEx ─────────────────────────────────────────────────

STDMETHODIMP CangJieTextService::Activate(ITfThreadMgr* ptim, TfClientId tid) {
    return ActivateEx(ptim, tid, 0);
}

STDMETHODIMP CangJieTextService::ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD /*dwFlags*/) {
    if (!ptim) return E_INVALIDARG;

    m_pThreadMgr = ptim;
    m_pThreadMgr->AddRef();
    m_tfClientId = tid;
    m_isChineseMode = true;

    if (!InitThreadMgrEventSink() || !InitKeyEventSink()) {
        Deactivate();
        return E_FAIL;
    }

    InitDisplayAttributeGuidAtom();
    InitLangBarItem();
    SyncKeyboardOpenCloseCompartment(true);

    m_candidateWindow = std::make_unique<CandidateWindow>(
        [this](int visibleIndex) { OnCandidateClicked(visibleIndex); });

    // Attach text edit sink to currently focused document if one exists.
    ITfDocumentMgr* pFocusDoc = nullptr;
    if (SUCCEEDED(m_pThreadMgr->GetFocus(&pFocusDoc)) && pFocusDoc) {
        AdviseTextEditSink(pFocusDoc);
        pFocusDoc->Release();
    }

    // Ensure bundled cangjie-daemon.exe is running & connected.
    m_daemon.EnsureStarted();
    return S_OK;
}

STDMETHODIMP CangJieTextService::Deactivate() {
    UnadviseTextEditSink();
    UninitLangBarItem();
    UninitKeyEventSink();
    UninitThreadMgrEventSink();

    if (m_pComposition) {
        m_pComposition->Release();
        m_pComposition = nullptr;
    }

    if (m_candidateWindow) {
        m_candidateWindow->Destroy();
        m_candidateWindow.reset();
    }

    m_daemon.Disconnect();

    m_buffer.clear();
    m_recentContext.clear();
    m_candidates.clear();
    m_isPrefixPreview = false;
    m_isShowingAssociations = false;
    m_hasNavigatedCandidates = false;
    m_selectedIndex = 0;

    if (m_pThreadMgr) {
        m_pThreadMgr->Release();
        m_pThreadMgr = nullptr;
    }
    m_tfClientId = TF_CLIENTID_NULL;
    return S_OK;
}

// ── Sink Initialization ─────────────────────────────────────────────────────

bool CangJieTextService::InitThreadMgrEventSink() {
    ITfSource* pSource = nullptr;
    if (FAILED(m_pThreadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&pSource))) ||
        !pSource) {
        return false;
    }
    HRESULT hr = pSource->AdviseSink(
        IID_ITfThreadMgrEventSink,
        static_cast<ITfThreadMgrEventSink*>(this),
        &m_threadMgrEventSinkCookie);
    pSource->Release();
    return SUCCEEDED(hr);
}

void CangJieTextService::UninitThreadMgrEventSink() {
    if (!m_pThreadMgr || m_threadMgrEventSinkCookie == TF_INVALID_COOKIE) return;
    ITfSource* pSource = nullptr;
    if (SUCCEEDED(m_pThreadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&pSource))) &&
        pSource) {
        pSource->UnadviseSink(m_threadMgrEventSinkCookie);
        pSource->Release();
    }
    m_threadMgrEventSinkCookie = TF_INVALID_COOKIE;
}

bool CangJieTextService::InitKeyEventSink() {
    ITfKeystrokeMgr* pKeystrokeMgr = nullptr;
    if (FAILED(m_pThreadMgr->QueryInterface(
            IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&pKeystrokeMgr))) ||
        !pKeystrokeMgr) {
        return false;
    }
    HRESULT hr = pKeystrokeMgr->AdviseKeyEventSink(
        m_tfClientId, static_cast<ITfKeyEventSink*>(this), TRUE);
    pKeystrokeMgr->Release();
    return SUCCEEDED(hr);
}

void CangJieTextService::UninitKeyEventSink() {
    if (!m_pThreadMgr) return;
    ITfKeystrokeMgr* pKeystrokeMgr = nullptr;
    if (SUCCEEDED(m_pThreadMgr->QueryInterface(
            IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&pKeystrokeMgr))) &&
        pKeystrokeMgr) {
        pKeystrokeMgr->UnadviseKeyEventSink(m_tfClientId);
        pKeystrokeMgr->Release();
    }
}

bool CangJieTextService::InitDisplayAttributeGuidAtom() {
    ITfCategoryMgr* pCategoryMgr = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITfCategoryMgr, reinterpret_cast<void**>(&pCategoryMgr));
    if (FAILED(hr) || !pCategoryMgr) return false;

    hr = pCategoryMgr->RegisterGUID(GUID_CangJieDisplayAttrInput, &m_atomDisplayAttrInput);
    pCategoryMgr->Release();
    return SUCCEEDED(hr);
}

bool CangJieTextService::InitLangBarItem() {
    ITfLangBarItemMgr* pLangBarMgr = nullptr;
    if (FAILED(m_pThreadMgr->QueryInterface(
            IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&pLangBarMgr))) ||
        !pLangBarMgr) {
        return false;
    }
    m_pLangBarButton = new (std::nothrow) CangJieLangBarButton([this]() { ToggleChineseMode(); });
    if (!m_pLangBarButton) {
        pLangBarMgr->Release();
        return false;
    }
    m_pLangBarButton->SetChineseMode(m_isChineseMode);
    HRESULT hr = pLangBarMgr->AddItem(static_cast<ITfLangBarItem*>(m_pLangBarButton));
    pLangBarMgr->Release();
    if (FAILED(hr)) {
        m_pLangBarButton->Release();
        m_pLangBarButton = nullptr;
        return false;
    }
    return true;
}

void CangJieTextService::UninitLangBarItem() {
    if (!m_pLangBarButton) return;
    if (m_pThreadMgr) {
        ITfLangBarItemMgr* pLangBarMgr = nullptr;
        if (SUCCEEDED(m_pThreadMgr->QueryInterface(
                IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&pLangBarMgr))) &&
            pLangBarMgr) {
            pLangBarMgr->RemoveItem(static_cast<ITfLangBarItem*>(m_pLangBarButton));
            pLangBarMgr->Release();
        }
    }
    m_pLangBarButton->Release();
    m_pLangBarButton = nullptr;
}

void CangJieTextService::SyncKeyboardOpenCloseCompartment(bool isOpen) {
    if (!m_pThreadMgr) return;
    ITfCompartmentMgr* pCompMgr = nullptr;
    if (FAILED(m_pThreadMgr->QueryInterface(
            IID_ITfCompartmentMgr, reinterpret_cast<void**>(&pCompMgr))) ||
        !pCompMgr) {
        return;
    }
    ITfCompartment* pComp = nullptr;
    if (SUCCEEDED(pCompMgr->GetCompartment(kGuidCompartmentKeyboardOpenClose, &pComp)) && pComp) {
        VARIANT var{};
        var.vt = VT_I4;
        var.lVal = isOpen ? 1 : 0;
        pComp->SetValue(m_tfClientId, &var);
        pComp->Release();
    }
    pCompMgr->Release();
}

void CangJieTextService::ToggleChineseMode() {
    m_isChineseMode = !m_isChineseMode;
    if (!m_isChineseMode) {
        if (!m_buffer.empty() && m_pTextEditSinkContext) {
            ClearBuffer(m_pTextEditSinkContext, false);
        }
        DismissAssociations();
        m_recentContext.clear();
    }
    if (m_pLangBarButton) {
        m_pLangBarButton->SetChineseMode(m_isChineseMode);
    }
    SyncKeyboardOpenCloseCompartment(m_isChineseMode);
}

void CangJieTextService::AdviseTextEditSink(ITfDocumentMgr* pDocMgr) {
    UnadviseTextEditSink();
    if (!pDocMgr) return;

    ITfContext* pContext = nullptr;
    if (FAILED(pDocMgr->GetTop(&pContext)) || !pContext) return;

    ITfSource* pSource = nullptr;
    if (SUCCEEDED(pContext->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&pSource))) &&
        pSource) {
        if (SUCCEEDED(pSource->AdviseSink(
                IID_ITfTextEditSink, static_cast<ITfTextEditSink*>(this), &m_textEditSinkCookie))) {
            m_pTextEditSinkContext = pContext;
            m_pTextEditSinkContext->AddRef();
        }
        pSource->Release();
    }
    pContext->Release();
}

void CangJieTextService::UnadviseTextEditSink() {
    if (!m_pTextEditSinkContext) return;
    if (m_textEditSinkCookie != TF_INVALID_COOKIE) {
        ITfSource* pSource = nullptr;
        if (SUCCEEDED(m_pTextEditSinkContext->QueryInterface(
                IID_ITfSource, reinterpret_cast<void**>(&pSource))) &&
            pSource) {
            pSource->UnadviseSink(m_textEditSinkCookie);
            pSource->Release();
        }
        m_textEditSinkCookie = TF_INVALID_COOKIE;
    }
    m_pTextEditSinkContext->Release();
    m_pTextEditSinkContext = nullptr;
}

// ── ITfThreadMgrEventSink ───────────────────────────────────────────────────

STDMETHODIMP CangJieTextService::OnInitDocumentMgr(ITfDocumentMgr* /*pdim*/) { return S_OK; }
STDMETHODIMP CangJieTextService::OnUninitDocumentMgr(ITfDocumentMgr* /*pdim*/) { return S_OK; }
STDMETHODIMP CangJieTextService::OnPushContext(ITfContext* /*pic*/) { return S_OK; }
STDMETHODIMP CangJieTextService::OnPopContext(ITfContext* /*pic*/) { return S_OK; }

STDMETHODIMP CangJieTextService::OnSetFocus(
    ITfDocumentMgr* pdimFocus, ITfDocumentMgr* /*pdimPrevFocus*/) {
    std::fill(std::begin(m_eatenKeys), std::end(m_eatenKeys), false);
    m_shiftAlone = false;
    if (!m_buffer.empty() && m_pTextEditSinkContext) {
        ClearBuffer(m_pTextEditSinkContext, false);
    }
    DismissAssociations();
    m_recentContext.clear();
    AdviseTextEditSink(pdimFocus);
    return S_OK;
}

// ── ITfCompositionSink ──────────────────────────────────────────────────────

STDMETHODIMP CangJieTextService::OnCompositionTerminated(
    TfEditCookie /*ecWrite*/, ITfComposition* pComposition) {
    if (pComposition && pComposition == m_pComposition) {
        m_pComposition->Release();
        m_pComposition = nullptr;
    }
    m_buffer.clear();
    m_candidates.clear();
    m_isPrefixPreview = false;
    m_isShowingAssociations = false;
    m_hasNavigatedCandidates = false;
    m_selectedIndex = 0;
    if (m_candidateWindow) {
        m_candidateWindow->Hide();
    }
    return S_OK;
}

// ── ITfTextEditSink ─────────────────────────────────────────────────────────

STDMETHODIMP CangJieTextService::OnEndEdit(
    ITfContext* /*pic*/, TfEditCookie /*ecReadOnly*/, ITfEditRecord* pEditRecord) {
    if (m_inOwnEditSession || !pEditRecord) return S_OK;

    // Ignore asynchronous OnEndEdit notifications echoed by Chromium/Electron/WinUI
    // right after our own commit edit session finishes, so post-commit associations stay open.
    if (m_lastCommitMs != 0 && (GetTickCount64() - m_lastCommitMs) < 250) {
        return S_OK;
    }

    // External selection change or edit (e.g. user clicked elsewhere with the mouse):
    // dismiss post-commit association popup immediately.
    BOOL selChanged = FALSE;
    if (SUCCEEDED(pEditRecord->GetSelectionStatus(&selChanged)) && selChanged) {
        if (m_isShowingAssociations) {
            DismissAssociations();
            m_recentContext.clear();
        }
    }
    return S_OK;
}

// ── ITfDisplayAttributeProvider ─────────────────────────────────────────────

STDMETHODIMP CangJieTextService::EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** ppEnum) {
    if (!ppEnum) return E_INVALIDARG;
    auto* en = new (std::nothrow) CangJieEnumDisplayAttributeInfo();
    if (!en) return E_OUTOFMEMORY;
    *ppEnum = en;
    return S_OK;
}

STDMETHODIMP CangJieTextService::GetDisplayAttributeInfo(
    REFGUID guid, ITfDisplayAttributeInfo** ppInfo) {
    if (!ppInfo) return E_INVALIDARG;
    *ppInfo = nullptr;
    if (IsEqualGUID(guid, GUID_CangJieDisplayAttrInput)) {
        auto* info = new (std::nothrow) CangJieDisplayAttributeInfo();
        if (!info) return E_OUTOFMEMORY;
        *ppInfo = info;
        return S_OK;
    }
    return E_INVALIDARG;
}

// ── Edit Session & TSF Text Manipulation ────────────────────────────────────

HRESULT CangJieTextService::RunEditSession(
    ITfContext* pContext, DWORD flags, std::function<HRESULT(TfEditCookie)> fn) {
    if (!pContext) return E_INVALIDARG;
    auto* session = new (std::nothrow) CallbackEditSession([this, fn = std::move(fn)](TfEditCookie ec) {
        m_inOwnEditSession = true;
        HRESULT hr = fn(ec);
        m_inOwnEditSession = false;
        return hr;
    });
    if (!session) return E_OUTOFMEMORY;

    HRESULT hrSession = S_OK;
    HRESULT hr = pContext->RequestEditSession(m_tfClientId, session, flags, &hrSession);
    session->Release();
    return SUCCEEDED(hr) ? hrSession : hr;
}

HRESULT CangJieTextService::SetCompositionTextInSession(
    TfEditCookie ec, ITfContext* pContext, const std::wstring& text) {
    if (!m_pComposition) {
        ITfContextComposition* pCtxComp = nullptr;
        ITfInsertAtSelection* pInsert = nullptr;
        if (FAILED(pContext->QueryInterface(
                IID_ITfContextComposition, reinterpret_cast<void**>(&pCtxComp))) ||
            !pCtxComp) {
            return E_FAIL;
        }
        if (FAILED(pContext->QueryInterface(
                IID_ITfInsertAtSelection, reinterpret_cast<void**>(&pInsert))) ||
            !pInsert) {
            pCtxComp->Release();
            return E_FAIL;
        }

        ITfRange* pRangeInsert = nullptr;
        HRESULT hr = pInsert->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &pRangeInsert);
        pInsert->Release();
        if (SUCCEEDED(hr) && pRangeInsert) {
            // Capture existing caret coordinates BEFORE SetText so Chromium/Electron
            // never returns TS_E_NOLAYOUT on the very first keystroke.
            UpdateCaretRectInSession(ec, pContext, pRangeInsert);
            hr = pCtxComp->StartComposition(
                ec, pRangeInsert, static_cast<ITfCompositionSink*>(this), &m_pComposition);
            pRangeInsert->Release();
        }
        pCtxComp->Release();
        if (FAILED(hr) || !m_pComposition) return hr;
    }

    ITfRange* pRange = nullptr;
    HRESULT hr = m_pComposition->GetRange(&pRange);
    if (FAILED(hr) || !pRange) return hr;

    hr = pRange->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));

    // Apply dotted/solid input display attribute underline
    if (SUCCEEDED(hr) && m_atomDisplayAttrInput != TF_INVALID_GUIDATOM) {
        ITfProperty* pProp = nullptr;
        if (SUCCEEDED(pContext->GetProperty(kGuidPropAttribute, &pProp)) && pProp) {
            VARIANT var{};
            var.vt = VT_I4;
            var.lVal = static_cast<LONG>(m_atomDisplayAttrInput);
            pProp->SetValue(ec, pRange, &var);
            pProp->Release();
        }
    }

    UpdateCaretRectInSession(ec, pContext, pRange);

    // Move caret to end of composition
    ITfRange* pSelRange = nullptr;
    if (SUCCEEDED(pRange->Clone(&pSelRange)) && pSelRange) {
        pSelRange->Collapse(ec, TF_ANCHOR_END);
        TF_SELECTION sel{};
        sel.range = pSelRange;
        sel.style.ase = TF_AE_NONE;
        sel.style.fInterimChar = FALSE;
        pContext->SetSelection(ec, 1, &sel);
        pSelRange->Release();
    }

    pRange->Release();
    return hr;
}

HRESULT CangJieTextService::CommitTextInSession(
    TfEditCookie ec, ITfContext* pContext, const std::wstring& text) {
    if (m_pComposition) {
        ITfRange* pRange = nullptr;
        HRESULT hr = m_pComposition->GetRange(&pRange);
        if (SUCCEEDED(hr) && pRange) {
            pRange->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));

            // Clear composing underline property before ending composition
            ITfProperty* pProp = nullptr;
            if (SUCCEEDED(pContext->GetProperty(kGuidPropAttribute, &pProp)) && pProp) {
                pProp->Clear(ec, pRange);
                pProp->Release();
            }

            pRange->Collapse(ec, TF_ANCHOR_END);
            TF_SELECTION sel{};
            sel.range = pRange;
            sel.style.ase = TF_AE_NONE;
            sel.style.fInterimChar = FALSE;
            pContext->SetSelection(ec, 1, &sel);

            UpdateCaretRectInSession(ec, pContext, pRange);
            pRange->Release();
        }
        m_pComposition->EndComposition(ec);
        m_pComposition->Release();
        m_pComposition = nullptr;
        return S_OK;
    }

    // No active composition (e.g. association commit or full-width punctuation): insert at selection.
    ITfInsertAtSelection* pInsert = nullptr;
    if (FAILED(pContext->QueryInterface(
            IID_ITfInsertAtSelection, reinterpret_cast<void**>(&pInsert))) ||
        !pInsert) {
        return E_FAIL;
    }

    ITfRange* pRange = nullptr;
    HRESULT hr = pInsert->InsertTextAtSelection(
        ec, 0, text.c_str(), static_cast<LONG>(text.size()), &pRange);
    pInsert->Release();
    if (SUCCEEDED(hr) && pRange) {
        pRange->Collapse(ec, TF_ANCHOR_END);
        TF_SELECTION sel{};
        sel.range = pRange;
        sel.style.ase = TF_AE_NONE;
        sel.style.fInterimChar = FALSE;
        pContext->SetSelection(ec, 1, &sel);

        UpdateCaretRectInSession(ec, pContext, pRange);
        pRange->Release();
    }
    return hr;
}

HRESULT CangJieTextService::ClearCompositionInSession(TfEditCookie ec, ITfContext* pContext) {
    if (!m_pComposition) return S_OK;

    ITfRange* pRange = nullptr;
    if (SUCCEEDED(m_pComposition->GetRange(&pRange)) && pRange) {
        pRange->SetText(ec, 0, L"", 0);
        ITfProperty* pProp = nullptr;
        if (SUCCEEDED(pContext->GetProperty(kGuidPropAttribute, &pProp)) && pProp) {
            pProp->Clear(ec, pRange);
            pProp->Release();
        }
        pRange->Collapse(ec, TF_ANCHOR_START);
        TF_SELECTION sel{};
        sel.range = pRange;
        sel.style.ase = TF_AE_NONE;
        sel.style.fInterimChar = FALSE;
        pContext->SetSelection(ec, 1, &sel);
        pRange->Release();
    }

    m_pComposition->EndComposition(ec);
    m_pComposition->Release();
    m_pComposition = nullptr;
    return S_OK;
}

void CangJieTextService::UpdateCaretRectInSession(
    TfEditCookie ec, ITfContext* pContext, ITfRange* pRange) {
    if (!pContext || !pRange) return;
    ITfContextView* pView = nullptr;
    if (SUCCEEDED(pContext->GetActiveView(&pView)) && pView) {
        RECT rc{};
        BOOL clipped = FALSE;
        if (SUCCEEDED(pView->GetTextExt(ec, pRange, &rc, &clipped)) &&
            (rc.left != 0 || rc.top != 0 || rc.right != 0 || rc.bottom != 0)) {
            m_caretRect = rc;
        }
        pView->Release();
    }
}

RECT CangJieTextService::FallbackCaretRect() const {
    if (m_caretRect.left != 0 || m_caretRect.top != 0 ||
        m_caretRect.right != 0 || m_caretRect.bottom != 0) {
        return m_caretRect;
    }
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    if (GetGUIThreadInfo(0, &gti) && gti.hwndCaret) {
        POINT tl{gti.rcCaret.left, gti.rcCaret.top};
        POINT br{gti.rcCaret.right, gti.rcCaret.bottom};
        ClientToScreen(gti.hwndCaret, &tl);
        ClientToScreen(gti.hwndCaret, &br);
        return RECT{tl.x, tl.y, br.x, br.y};
    }
    POINT pt{};
    GetCursorPos(&pt);
    return RECT{pt.x, pt.y, pt.x + 2, pt.y + 20};
}

// ── ITfKeyEventSink ─────────────────────────────────────────────────────────

STDMETHODIMP CangJieTextService::OnSetFocus(BOOL fForeground) {
    if (!fForeground) {
        DismissAssociations();
    }
    return S_OK;
}

STDMETHODIMP CangJieTextService::OnPreservedKey(
    ITfContext* /*pic*/, REFGUID /*rguid*/, BOOL* pfEaten) {
    if (pfEaten) *pfEaten = FALSE;
    return S_OK;
}

STDMETHODIMP CangJieTextService::OnTestKeyDown(
    ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) return E_INVALIDARG;
    *pfEaten = FALSE;

    // Lone Shift tap detection for Chinese/English mode toggle
    if (wParam == VK_SHIFT || wParam == VK_LSHIFT || wParam == VK_RSHIFT) {
        bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
        bool isRepeat = (static_cast<ULONG_PTR>(lParam) & (static_cast<ULONG_PTR>(1) << 30)) != 0;
        if (!isRepeat && !ctrlDown && !altDown && m_buffer.empty()) {
            m_shiftAlone = true;
            m_shiftDownMs = GetTickCount64();
        }
        return S_OK;
    }
    m_shiftAlone = false;

    KeyAction act = ClassifyKey(wParam, lParam, false, pic);
    *pfEaten = (act == KeyAction::Eat) ? TRUE : FALSE;
    return S_OK;
}

STDMETHODIMP CangJieTextService::OnKeyDown(
    ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) return E_INVALIDARG;
    KeyAction act = ClassifyKey(wParam, lParam, true, pic);
    bool eaten = (act == KeyAction::Eat);
    if (eaten && wParam < 256) {
        m_eatenKeys[wParam] = true;
    }
    *pfEaten = eaten ? TRUE : FALSE;
    return S_OK;
}

STDMETHODIMP CangJieTextService::OnTestKeyUp(
    ITfContext* /*pic*/, WPARAM wParam, LPARAM /*lParam*/, BOOL* pfEaten) {
    if (!pfEaten) return E_INVALIDARG;
    *pfEaten = FALSE;

    if ((wParam == VK_SHIFT || wParam == VK_LSHIFT || wParam == VK_RSHIFT) && m_shiftAlone) {
        m_shiftAlone = false;
        bool mouseDown = ((GetKeyState(VK_LBUTTON) & 0x8000) != 0) ||
                         ((GetKeyState(VK_RBUTTON) & 0x8000) != 0);
        ULONGLONG elapsed = GetTickCount64() - m_shiftDownMs;
        if (!mouseDown && elapsed <= 500 && m_buffer.empty()) {
            ToggleChineseMode();
        }
        return S_OK;
    }

    if (wParam < 256 && m_eatenKeys[wParam]) {
        *pfEaten = TRUE;
    }
    return S_OK;
}

STDMETHODIMP CangJieTextService::OnKeyUp(
    ITfContext* /*pic*/, WPARAM wParam, LPARAM /*lParam*/, BOOL* pfEaten) {
    if (!pfEaten) return E_INVALIDARG;
    if (wParam < 256 && m_eatenKeys[wParam]) {
        m_eatenKeys[wParam] = false;
        *pfEaten = TRUE;
    } else {
        *pfEaten = FALSE;
    }
    return S_OK;
}

// ── Keystroke State Machine (Parity with macOS CangJieInputController) ──────

CangJieTextService::KeyAction CangJieTextService::ClassifyKey(
    WPARAM wParam, LPARAM /*lParam*/, bool execute, ITfContext* pContext) {
    if (!m_isChineseMode) {
        return KeyAction::PassThrough;
    }

    // Never intercept Ctrl / Alt / Win shortcuts (Ctrl+C, Ctrl+V, Alt+Tab, Win+Space, etc.)
    bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
    bool winDown = ((GetKeyState(VK_LWIN) & 0x8000) != 0) ||
                   ((GetKeyState(VK_RWIN) & 0x8000) != 0);
    if (ctrlDown || altDown || winDown) {
        if (!execute && m_isShowingAssociations) {
            DismissAssociations();
        }
        return KeyAction::PassThrough;
    }

    bool shiftDown = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    bool capsLock = (GetKeyState(VK_CAPITAL) & 0x0001) != 0;

    // ── Mode 1: Post-commit association mode (buffer empty, popup visible) ──
    if (m_buffer.empty() && m_isShowingAssociations) {
        if (wParam == VK_TAB) {
            if (execute) {
                if (!m_candidates.empty()) {
                    int idx = std::clamp(m_selectedIndex, 0, static_cast<int>(m_candidates.size()) - 1);
                    CommitCandidate(m_candidates[idx], "", pContext);
                } else {
                    DismissAssociations();
                }
            }
            return KeyAction::Eat;
        }
        if (wParam == VK_RETURN) {
            // Commit if user explicitly moved selection with Up/Down;
            // otherwise close popup safely WITHOUT sending chat message!
            if (execute) {
                if (m_hasNavigatedCandidates && !m_candidates.empty()) {
                    int idx = std::clamp(m_selectedIndex, 0, static_cast<int>(m_candidates.size()) - 1);
                    CommitCandidate(m_candidates[idx], "", pContext);
                } else {
                    DismissAssociations();
                    m_recentContext.clear();
                }
            }
            return KeyAction::Eat;
        }
        if (wParam == VK_ESCAPE) {
            if (execute) {
                DismissAssociations();
            }
            return KeyAction::Eat;
        }
        if (wParam == VK_DOWN) {
            if (execute) NavigateCandidates(1);
            return KeyAction::Eat;
        }
        if (wParam == VK_UP) {
            if (execute) NavigateCandidates(-1);
            return KeyAction::Eat;
        }
        if (wParam == VK_SPACE) {
            if (execute) {
                DismissAssociations();
                m_recentContext.clear();
                RunEditSession(pContext, TF_ES_SYNC | TF_ES_READWRITE,
                               [this, pContext](TfEditCookie ec) {
                                   return CommitTextInSession(ec, pContext, L" ");
                               });
            }
            return KeyAction::Eat;
        }
        if (wParam == VK_BACK) {
            if (!execute) {
                DismissAssociations();
                PopLastCodepoint(m_recentContext);
            }
            return KeyAction::PassThrough;
        }

        // Number keys 1-9 select association directly
        int digit = KeyToDigit1To9(wParam, shiftDown);
        if (digit >= 1 && digit <= 9) {
            int pageStart = (m_selectedIndex / kPageSize) * kPageSize;
            int idx = pageStart + (digit - 1);
            if (idx < static_cast<int>(m_candidates.size())) {
                if (execute) {
                    CommitCandidate(m_candidates[idx], "", pContext);
                }
                return KeyAction::Eat;
            }
        }

        // Any other key (new Cangjie letter, punctuation, etc.):
        // dismiss association popup and continue to Modes 3 & 4.
        if (execute) {
            DismissAssociations();
        }
    }

    // ── Mode 2: Active Cangjie composition (buffer non-empty) ───────────────
    if (!m_buffer.empty()) {
        if (wParam == VK_RETURN) {
            if (execute) {
                if (m_hasNavigatedCandidates && !m_candidates.empty()) {
                    int idx = std::clamp(m_selectedIndex, 0, static_cast<int>(m_candidates.size()) - 1);
                    std::string usedCode = m_isPrefixPreview ? "" : m_buffer;
                    CommitCandidate(m_candidates[idx], usedCode, pContext);
                } else {
                    CommitFromBuffer(false, pContext);
                }
            }
            return KeyAction::Eat;
        }
        if (wParam == VK_TAB) {
            if (execute) {
                if (m_hasNavigatedCandidates && !m_candidates.empty()) {
                    int idx = std::clamp(m_selectedIndex, 0, static_cast<int>(m_candidates.size()) - 1);
                    std::string usedCode = m_isPrefixPreview ? "" : m_buffer;
                    CommitCandidate(m_candidates[idx], usedCode, pContext);
                } else {
                    CommitFromBuffer(true, pContext);
                }
            }
            return KeyAction::Eat;
        }
        if (wParam == VK_SPACE) {
            if (execute) {
                if (m_hasNavigatedCandidates && !m_candidates.empty()) {
                    int idx = std::clamp(m_selectedIndex, 0, static_cast<int>(m_candidates.size()) - 1);
                    std::string usedCode = m_isPrefixPreview ? "" : m_buffer;
                    CommitCandidate(m_candidates[idx], usedCode, pContext);
                } else {
                    CommitFromBuffer(false, pContext);
                }
            }
            return KeyAction::Eat;
        }
        if (wParam == VK_BACK) {
            if (execute) {
                m_buffer.pop_back();
                UpdateComposition(pContext);
            }
            return KeyAction::Eat;
        }
        if (wParam == VK_ESCAPE) {
            if (execute) {
                ClearBuffer(pContext);
            }
            return KeyAction::Eat;
        }
        if (wParam == VK_DOWN || wParam == VK_RIGHT) {
            if (execute) NavigateCandidates(1);
            return KeyAction::Eat;
        }
        if (wParam == VK_UP || wParam == VK_LEFT) {
            if (execute) NavigateCandidates(-1);
            return KeyAction::Eat;
        }
        if (wParam == VK_NEXT) { // PageDown
            if (execute) NavigateCandidates(kPageSize);
            return KeyAction::Eat;
        }
        if (wParam == VK_PRIOR) { // PageUp
            if (execute) NavigateCandidates(-kPageSize);
            return KeyAction::Eat;
        }

        // Number keys 1-9 select candidate directly
        int digit = KeyToDigit1To9(wParam, shiftDown);
        if (digit >= 1 && digit <= 9) {
            if (execute) {
                int pageStart = (m_selectedIndex / kPageSize) * kPageSize;
                int idx = pageStart + (digit - 1);
                if (idx < static_cast<int>(m_candidates.size())) {
                    std::string usedCode = m_isPrefixPreview ? "" : m_buffer;
                    CommitCandidate(m_candidates[idx], usedCode, pContext);
                }
            }
            return KeyAction::Eat;
        }
    }

    // ── Mode 3: Start or continue Cangjie code (lowercase a-z) ──────────────
    if (wParam >= 'A' && wParam <= 'Z' && !shiftDown && !capsLock) {
        if (execute) {
            if (m_buffer.size() < 5) {
                m_buffer.push_back(static_cast<char>('a' + (wParam - 'A')));
                UpdateComposition(pContext);
            } else {
                MessageBeep(MB_OK);
            }
        }
        return KeyAction::Eat;
    }

    // Ignore other keys while actively composing so garbage doesn't leak mid-code.
    if (!m_buffer.empty()) {
        return KeyAction::Eat;
    }

    // ── Mode 4: Full-width punctuation when buffer is empty ─────────────────
    std::wstring fullWidth;
    if (LookupFullWidthPunctuation(wParam, shiftDown, fullWidth)) {
        if (execute) {
            DismissAssociations();
            RunEditSession(pContext, TF_ES_SYNC | TF_ES_READWRITE,
                           [this, pContext, &fullWidth](TfEditCookie ec) {
                               return CommitTextInSession(ec, pContext, fullWidth);
                           });
            m_recentContext.clear();
        }
        return KeyAction::Eat;
    }

    // Idle context reset on Return / Space / Backspace
    if (!execute) {
        if (m_isShowingAssociations) {
            DismissAssociations();
        }
        if (wParam == VK_RETURN || wParam == VK_SPACE) {
            m_recentContext.clear();
        } else if (wParam == VK_BACK) {
            PopLastCodepoint(m_recentContext);
        }
    }

    return KeyAction::PassThrough;
}

// ── Composition & Candidate Operations ──────────────────────────────────────

void CangJieTextService::UpdateComposition(ITfContext* pContext) {
    m_hasNavigatedCandidates = false;
    m_selectedIndex = 0;
    m_isShowingAssociations = false;

    if (m_buffer.empty()) {
        ClearBuffer(pContext);
        return;
    }

    std::wstring radicals = RadicalsForCode(m_buffer);
    RunEditSession(pContext, TF_ES_SYNC | TF_ES_READWRITE,
                   [this, pContext, &radicals](TfEditCookie ec) {
                       return SetCompositionTextInSession(ec, pContext, radicals);
                   });

    std::wstring prevChar = LastCodepoint(m_recentContext);
    SmartQueryResult res = m_daemon.QuerySmart(m_buffer, prevChar, 9);

    if (!res.exact.empty()) {
        m_candidates = std::move(res.exact);
        m_isPrefixPreview = false;
    } else if (!res.prefix.empty()) {
        m_candidates = std::move(res.prefix);
        m_isPrefixPreview = true;
    } else {
        m_candidates.clear();
        m_isPrefixPreview = false;
    }

    RefreshCandidateWindow();
}

void CangJieTextService::CommitFromBuffer(bool allowPrefixPreview, ITfContext* pContext) {
    if (m_buffer.empty()) return;

    if (m_isPrefixPreview && !allowPrefixPreview) {
        // Invalid or incomplete code with no exact match: beep & clear (never output raw radicals!)
        MessageBeep(MB_OK);
        ClearBuffer(pContext);
        return;
    }

    if (m_candidates.empty()) {
        MessageBeep(MB_OK);
        ClearBuffer(pContext);
        return;
    }

    std::string usedCode = m_isPrefixPreview ? "" : m_buffer;
    CommitCandidate(m_candidates.front(), usedCode, pContext);
}

void CangJieTextService::CommitCandidate(
    std::wstring text, std::string typedCode, ITfContext* pContext) {
    std::wstring contextBefore = m_recentContext;

    RunEditSession(pContext, TF_ES_SYNC | TF_ES_READWRITE,
                   [this, pContext, text](TfEditCookie ec) {
                       return CommitTextInSession(ec, pContext, text);
                   });

    m_buffer.clear();
    m_candidates.clear();
    m_isPrefixPreview = false;
    m_isShowingAssociations = false;
    m_hasNavigatedCandidates = false;
    m_selectedIndex = 0;
    m_lastCommitMs = GetTickCount64();

    AppendRecentContext(m_recentContext, text);

    // Record commit (choice freq + bigrams + 2..6 char phrases) & fetch next-word associations
    m_daemon.RecordCommit(typedCode, text, contextBefore);
    auto nextSuggestions = m_daemon.Predict(m_recentContext, 7);

    if (!nextSuggestions.empty()) {
        m_candidates = std::move(nextSuggestions);
        m_isShowingAssociations = true;
        m_hasNavigatedCandidates = false;
        m_selectedIndex = 0;
        RefreshCandidateWindow();
    } else if (m_candidateWindow) {
        m_candidateWindow->Hide();
    }
}

void CangJieTextService::ClearBuffer(ITfContext* pContext, bool sync) {
    m_buffer.clear();
    m_candidates.clear();
    m_isPrefixPreview = false;
    m_isShowingAssociations = false;
    m_hasNavigatedCandidates = false;
    m_selectedIndex = 0;

    if (pContext && m_pComposition) {
        DWORD flags = (sync ? TF_ES_SYNC : TF_ES_ASYNCDONTCARE) | TF_ES_READWRITE;
        RunEditSession(pContext, flags,
                       [this, pContext](TfEditCookie ec) {
                           return ClearCompositionInSession(ec, pContext);
                       });
    }
    if (m_candidateWindow) {
        m_candidateWindow->Hide();
    }
}

void CangJieTextService::DismissAssociations() {
    m_isShowingAssociations = false;
    m_hasNavigatedCandidates = false;
    m_selectedIndex = 0;
    if (m_buffer.empty()) {
        m_candidates.clear();
        if (m_candidateWindow) {
            m_candidateWindow->Hide();
        }
    }
}

void CangJieTextService::NavigateCandidates(int delta) {
    if (m_candidates.empty()) return;
    m_hasNavigatedCandidates = true;
    int maxIdx = static_cast<int>(m_candidates.size()) - 1;
    m_selectedIndex = std::clamp(m_selectedIndex + delta, 0, maxIdx);
    RefreshCandidateWindow();
}

void CangJieTextService::RefreshCandidateWindow() {
    if (!m_candidateWindow) return;
    if (m_candidates.empty()) {
        m_candidateWindow->Hide();
        return;
    }

    int total = static_cast<int>(m_candidates.size());
    int pageStart = (m_selectedIndex / kPageSize) * kPageSize;
    int pageEnd = std::min(total, pageStart + kPageSize);
    int totalPages = (total + kPageSize - 1) / kPageSize;
    int currentPage = (m_selectedIndex / kPageSize) + 1;

    CandidateDisplayState state;
    state.isAssociation = m_isShowingAssociations;
    state.selectedIndex = m_selectedIndex - pageStart;
    state.items.assign(m_candidates.begin() + pageStart, m_candidates.begin() + pageEnd);

    if (m_isShowingAssociations) {
        state.headerText = L"聯想";
        state.badgeText = L"Tab";
    } else {
        state.headerText = RadicalsForCode(m_buffer);
        if (m_isPrefixPreview) {
            state.badgeText = L"預覽";
        } else if (totalPages > 1) {
            state.badgeText = std::to_wstring(currentPage) + L"/" + std::to_wstring(totalPages);
        }
    }

    m_candidateWindow->Show(state, FallbackCaretRect());
}

void CangJieTextService::OnCandidateClicked(int visibleIndex) {
    if (!m_pTextEditSinkContext || m_candidates.empty()) return;
    int pageStart = (m_selectedIndex / kPageSize) * kPageSize;
    int idx = pageStart + visibleIndex;
    if (idx < 0 || idx >= static_cast<int>(m_candidates.size())) return;

    std::wstring chosen = m_candidates[idx];
    std::string usedCode = (!m_buffer.empty() && !m_isPrefixPreview) ? m_buffer : "";

    std::wstring contextBefore = m_recentContext;
    RunEditSession(m_pTextEditSinkContext, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE,
                   [this, chosen](TfEditCookie ec) {
                       return CommitTextInSession(ec, m_pTextEditSinkContext, chosen);
                   });

    m_buffer.clear();
    m_candidates.clear();
    m_isPrefixPreview = false;
    m_isShowingAssociations = false;
    m_hasNavigatedCandidates = false;
    m_selectedIndex = 0;
    m_lastCommitMs = GetTickCount64();

    AppendRecentContext(m_recentContext, chosen);
    m_daemon.RecordCommit(usedCode, chosen, contextBefore);
    auto nextSuggestions = m_daemon.Predict(m_recentContext, 7);

    if (!nextSuggestions.empty()) {
        m_candidates = std::move(nextSuggestions);
        m_isShowingAssociations = true;
        RefreshCandidateWindow();
    } else if (m_candidateWindow) {
        m_candidateWindow->Hide();
    }
}

// ── Static Text / Key Utilities ─────────────────────────────────────────────

std::wstring CangJieTextService::RadicalsForCode(const std::string& code) {
    std::wstring out;
    out.reserve(code.size());
    for (char c : code) {
        if (c >= 'a' && c <= 'z') {
            out += kRadicalTable[c - 'a'];
        } else {
            out.push_back(static_cast<wchar_t>(c));
        }
    }
    return out;
}

bool CangJieTextService::LookupFullWidthPunctuation(
    WPARAM wParam, bool shiftDown, std::wstring& out) {
    if (!shiftDown) {
        switch (wParam) {
            case VK_OEM_COMMA:  out = L"，"; return true;
            case VK_OEM_PERIOD: out = L"。"; return true;
            case VK_OEM_1:      out = L"；"; return true;
            case VK_OEM_4:      out = L"「"; return true;
            case VK_OEM_6:      out = L"」"; return true;
            case VK_OEM_5:      out = L"、"; return true;
            default: break;
        }
    } else {
        switch (wParam) {
            case VK_OEM_2: out = L"？"; return true;
            case '1':      out = L"！"; return true;
            case VK_OEM_1: out = L"："; return true;
            case '9':      out = L"（"; return true;
            case '0':      out = L"）"; return true;
            default: break;
        }
    }
    return false;
}

int CangJieTextService::KeyToDigit1To9(WPARAM wParam, bool shiftDown) {
    if (!shiftDown && wParam >= '1' && wParam <= '9') {
        return static_cast<int>(wParam - '0');
    }
    if ((GetKeyState(VK_NUMLOCK) & 0x0001) != 0 &&
        wParam >= VK_NUMPAD1 && wParam <= VK_NUMPAD9) {
        return static_cast<int>(wParam - VK_NUMPAD0);
    }
    return 0;
}

void CangJieTextService::PopLastCodepoint(std::wstring& s) {
    if (s.empty()) return;
    wchar_t last = s.back();
    s.pop_back();
    // If we popped the low surrogate of a UTF-16 surrogate pair, pop the high surrogate too.
    if (last >= 0xDC00 && last <= 0xDFFF && !s.empty() &&
        s.back() >= 0xD800 && s.back() <= 0xDBFF) {
        s.pop_back();
    }
}

std::wstring CangJieTextService::LastCodepoint(const std::wstring& s) {
    if (s.empty()) return L"";
    if (s.size() >= 2) {
        wchar_t lo = s.back();
        wchar_t hi = s[s.size() - 2];
        if (lo >= 0xDC00 && lo <= 0xDFFF && hi >= 0xD800 && hi <= 0xDBFF) {
            return s.substr(s.size() - 2, 2);
        }
    }
    return s.substr(s.size() - 1, 1);
}

void CangJieTextService::AppendRecentContext(std::wstring& ctx, const std::wstring& text) {
    ctx += text;
    constexpr size_t kMaxContextUnits = 24;
    if (ctx.size() > kMaxContextUnits) {
        size_t cut = ctx.size() - kMaxContextUnits;
        // Avoid splitting a UTF-16 surrogate pair
        if (cut < ctx.size() && ctx[cut] >= 0xDC00 && ctx[cut] <= 0xDFFF) {
            ++cut;
        }
        ctx.erase(0, cut);
    }
}

} // namespace cangjie
