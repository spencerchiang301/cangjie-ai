#include "LangBar.h"
#include "../resources/resource.h"

#include <oleauto.h>
#include <olectl.h>

namespace cangjie {

namespace {
constexpr DWORD kLangBarSinkCookie = 0x434A4C42; // 'CJLB'
}

CangJieLangBarButton::CangJieLangBarButton(std::function<void()> onToggle)
    : m_onToggle(std::move(onToggle)) {
    DllAddRef();
    m_info.clsidService = CLSID_CangJieTextService;
    m_info.guidItem = kGuidLbiInputMode;
    m_info.dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_SHOWNINTRAY;
    m_info.ulSort = 0;
    wcscpy_s(m_info.szDescription, L"倉頡 AI 中／英切換");
}

CangJieLangBarButton::~CangJieLangBarButton() {
    if (m_pSink) {
        m_pSink->Release();
        m_pSink = nullptr;
    }
    DllRelease();
}

void CangJieLangBarButton::SetChineseMode(bool isChinese) {
    if (m_isChinese == isChinese) return;
    m_isChinese = isChinese;
    if (m_pSink) {
        m_pSink->OnUpdate(TF_LBI_ICON | TF_LBI_TEXT | TF_LBI_TOOLTIP);
    }
}

STDMETHODIMP CangJieLangBarButton::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_INVALIDARG;
    *ppvObj = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ITfLangBarItem) ||
        IsEqualIID(riid, IID_ITfLangBarItemButton)) {
        *ppvObj = static_cast<ITfLangBarItemButton*>(this);
        AddRef();
        return S_OK;
    }
    if (IsEqualIID(riid, IID_ITfSource)) {
        *ppvObj = static_cast<ITfSource*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CangJieLangBarButton::AddRef() {
    return static_cast<ULONG>(m_refCount.fetch_add(1, std::memory_order_relaxed) + 1);
}

STDMETHODIMP_(ULONG) CangJieLangBarButton::Release() {
    LONG ref = m_refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (ref == 0) {
        delete this;
    }
    return static_cast<ULONG>(ref);
}

STDMETHODIMP CangJieLangBarButton::GetInfo(TF_LANGBARITEMINFO* pInfo) {
    if (!pInfo) return E_INVALIDARG;
    *pInfo = m_info;
    return S_OK;
}

STDMETHODIMP CangJieLangBarButton::GetStatus(DWORD* pdwStatus) {
    if (!pdwStatus) return E_INVALIDARG;
    *pdwStatus = 0;
    return S_OK;
}

STDMETHODIMP CangJieLangBarButton::Show(BOOL /*fShow*/) {
    return E_NOTIMPL;
}

STDMETHODIMP CangJieLangBarButton::GetTooltipString(BSTR* pbstrToolTip) {
    if (!pbstrToolTip) return E_INVALIDARG;
    const wchar_t* tip = m_isChinese
        ? L"倉頡 AI（中文模式 — 點擊或按 Shift 切換英文）"
        : L"倉頡 AI（英文模式 — 點擊或按 Shift 切換中文）";
    *pbstrToolTip = SysAllocString(tip);
    return *pbstrToolTip ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CangJieLangBarButton::OnClick(TfLBIClick click, POINT /*pt*/, const RECT* /*prcArea*/) {
    if (click == TF_LBI_CLK_LEFT && m_onToggle) {
        m_onToggle();
    }
    return S_OK;
}

STDMETHODIMP CangJieLangBarButton::InitMenu(ITfMenu* /*pMenu*/) {
    return E_NOTIMPL;
}

STDMETHODIMP CangJieLangBarButton::OnMenuSelect(UINT /*wID*/) {
    return E_NOTIMPL;
}

STDMETHODIMP CangJieLangBarButton::GetIcon(HICON* phIcon) {
    if (!phIcon) return E_INVALIDARG;
    UINT resId = m_isChinese ? IDI_CANGJIE_ZH : IDI_CANGJIE_EN;
    int cx = GetSystemMetrics(SM_CXSMICON);
    int cy = GetSystemMetrics(SM_CYSMICON);
    *phIcon = static_cast<HICON>(LoadImageW(
        g_hInst, MAKEINTRESOURCEW(resId), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR));
    return *phIcon ? S_OK : E_FAIL;
}

STDMETHODIMP CangJieLangBarButton::GetText(BSTR* pbstrText) {
    if (!pbstrText) return E_INVALIDARG;
    *pbstrText = SysAllocString(m_isChinese ? L"倉" : L"英");
    return *pbstrText ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CangJieLangBarButton::AdviseSink(REFIID riid, IUnknown* punk, DWORD* pdwCookie) {
    if (!IsEqualIID(riid, IID_ITfLangBarItemSink)) {
        return CONNECT_E_CANNOTCONNECT;
    }
    if (m_pSink) {
        return CONNECT_E_ADVISELIMIT;
    }
    if (!punk || !pdwCookie) {
        return E_INVALIDARG;
    }
    HRESULT hr = punk->QueryInterface(IID_ITfLangBarItemSink, reinterpret_cast<void**>(&m_pSink));
    if (SUCCEEDED(hr)) {
        *pdwCookie = kLangBarSinkCookie;
    }
    return hr;
}

STDMETHODIMP CangJieLangBarButton::UnadviseSink(DWORD dwCookie) {
    if (dwCookie != kLangBarSinkCookie || !m_pSink) {
        return CONNECT_E_NOCONNECTION;
    }
    m_pSink->Release();
    m_pSink = nullptr;
    return S_OK;
}

} // namespace cangjie
