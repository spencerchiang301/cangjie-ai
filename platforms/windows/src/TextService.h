#pragma once

#include "CandidateWindow.h"
#include "DaemonClient.h"
#include "Globals.h"
#include "LangBar.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace cangjie {

class CangJieTextService final
    : public ITfTextInputProcessorEx,
      public ITfThreadMgrEventSink,
      public ITfKeyEventSink,
      public ITfCompositionSink,
      public ITfTextEditSink,
      public ITfDisplayAttributeProvider {
public:
    CangJieTextService();
    ~CangJieTextService();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfTextInputProcessor
    STDMETHODIMP Activate(ITfThreadMgr* ptim, TfClientId tid) override;
    STDMETHODIMP Deactivate() override;

    // ITfTextInputProcessorEx
    STDMETHODIMP ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) override;

    // ITfThreadMgrEventSink
    STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr* pdim) override;
    STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr* pdim) override;
    STDMETHODIMP OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr* pdimPrevFocus) override;
    STDMETHODIMP OnPushContext(ITfContext* pic) override;
    STDMETHODIMP OnPopContext(ITfContext* pic) override;

    // ITfKeyEventSink
    STDMETHODIMP OnSetFocus(BOOL fForeground) override;
    STDMETHODIMP OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) override;

    // ITfCompositionSink
    STDMETHODIMP OnCompositionTerminated(TfEditCookie ecWrite, ITfComposition* pComposition) override;

    // ITfTextEditSink
    STDMETHODIMP OnEndEdit(ITfContext* pic, TfEditCookie ecReadOnly, ITfEditRecord* pEditRecord) override;

    // ITfDisplayAttributeProvider
    STDMETHODIMP EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** ppEnum) override;
    STDMETHODIMP GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo** ppInfo) override;

private:
    enum class KeyAction {
        PassThrough,
        Eat,
    };

    // Lifecycle helpers
    bool InitThreadMgrEventSink();
    void UninitThreadMgrEventSink();
    bool InitKeyEventSink();
    void UninitKeyEventSink();
    bool InitDisplayAttributeGuidAtom();
    bool InitLangBarItem();
    void UninitLangBarItem();
    void AdviseTextEditSink(ITfDocumentMgr* pDocMgr);
    void UnadviseTextEditSink();
    void SyncKeyboardOpenCloseCompartment(bool isOpen);
    void ToggleChineseMode();

    // Edit session helper
    HRESULT RunEditSession(ITfContext* pContext, DWORD flags, std::function<HRESULT(TfEditCookie)> fn);

    // Composition & text helpers (called inside edit sessions)
    HRESULT SetCompositionTextInSession(TfEditCookie ec, ITfContext* pContext, const std::wstring& text);
    HRESULT CommitTextInSession(TfEditCookie ec, ITfContext* pContext, const std::wstring& text);
    HRESULT ClearCompositionInSession(TfEditCookie ec, ITfContext* pContext);
    void UpdateCaretRectInSession(TfEditCookie ec, ITfContext* pContext, ITfRange* pRange);
    RECT FallbackCaretRect() const;

    // Input logic (matching macOS CangJieInputController)
    KeyAction ClassifyKey(WPARAM wParam, LPARAM lParam, bool execute, ITfContext* pContext);
    void UpdateComposition(ITfContext* pContext);
    void CommitFromBuffer(bool allowPrefixPreview, ITfContext* pContext);
    void CommitCandidate(std::wstring text, std::string typedCode, ITfContext* pContext);
    void ClearBuffer(ITfContext* pContext, bool sync = true);
    void DismissAssociations();
    void NavigateCandidates(int delta);
    void RefreshCandidateWindow();
    void OnCandidateClicked(int visibleIndex);

    static std::wstring RadicalsForCode(const std::string& code);
    static bool LookupFullWidthPunctuation(WPARAM wParam, bool shiftDown, std::wstring& out);
    static int KeyToDigit1To9(WPARAM wParam, bool shiftDown);
    static void PopLastCodepoint(std::wstring& s);
    static std::wstring LastCodepoint(const std::wstring& s);
    static void AppendRecentContext(std::wstring& ctx, const std::wstring& text);

    std::atomic<LONG> m_refCount{1};
    ITfThreadMgr* m_pThreadMgr{nullptr};
    TfClientId m_tfClientId{TF_CLIENTID_NULL};
    DWORD m_threadMgrEventSinkCookie{TF_INVALID_COOKIE};
    ITfContext* m_pTextEditSinkContext{nullptr};
    DWORD m_textEditSinkCookie{TF_INVALID_COOKIE};
    ITfComposition* m_pComposition{nullptr};
    TfGuidAtom m_atomDisplayAttrInput{TF_INVALID_GUIDATOM};
    CangJieLangBarButton* m_pLangBarButton{nullptr};

    DaemonClient m_daemon;
    std::unique_ptr<CandidateWindow> m_candidateWindow;

    // Input state
    bool m_isChineseMode{true};
    bool m_inOwnEditSession{false};
    std::string m_buffer;                      // current Cangjie code e.g. "ab"
    std::wstring m_recentContext;              // rolling CJK context (up to 24 code units)
    std::vector<std::wstring> m_candidates;    // active candidates or post-commit associations
    bool m_isPrefixPreview{false};
    bool m_isShowingAssociations{false};
    bool m_hasNavigatedCandidates{false};
    int m_selectedIndex{0};
    RECT m_caretRect{};
    ULONGLONG m_lastCommitMs{0};

    // Keyup matching & lone-Shift toggle tracking
    bool m_eatenKeys[256]{};
    bool m_shiftAlone{false};
    ULONGLONG m_shiftDownMs{0};
};

} // namespace cangjie
