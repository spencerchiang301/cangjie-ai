#pragma once

#include "Globals.h"

#include <ctfutb.h>
#include <functional>

namespace cangjie {

class CangJieLangBarButton final : public ITfLangBarItemButton, public ITfSource {
public:
    explicit CangJieLangBarButton(std::function<void()> onToggle);
    ~CangJieLangBarButton();

    void SetChineseMode(bool isChinese);

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfLangBarItem
    STDMETHODIMP GetInfo(TF_LANGBARITEMINFO* pInfo) override;
    STDMETHODIMP GetStatus(DWORD* pdwStatus) override;
    STDMETHODIMP Show(BOOL fShow) override;
    STDMETHODIMP GetTooltipString(BSTR* pbstrToolTip) override;

    // ITfLangBarItemButton
    STDMETHODIMP OnClick(TfLBIClick click, POINT pt, const RECT* prcArea) override;
    STDMETHODIMP InitMenu(ITfMenu* pMenu) override;
    STDMETHODIMP OnMenuSelect(UINT wID) override;
    STDMETHODIMP GetIcon(HICON* phIcon) override;
    STDMETHODIMP GetText(BSTR* pbstrText) override;

    // ITfSource
    STDMETHODIMP AdviseSink(REFIID riid, IUnknown* punk, DWORD* pdwCookie) override;
    STDMETHODIMP UnadviseSink(DWORD dwCookie) override;

private:
    std::atomic<LONG> m_refCount{1};
    TF_LANGBARITEMINFO m_info{};
    ITfLangBarItemSink* m_pSink{nullptr};
    bool m_isChinese{true};
    std::function<void()> m_onToggle;
};

} // namespace cangjie
