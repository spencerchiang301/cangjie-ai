#pragma once

#include "Globals.h"

namespace cangjie {

class CangJieDisplayAttributeInfo final : public ITfDisplayAttributeInfo {
public:
    CangJieDisplayAttributeInfo();
    ~CangJieDisplayAttributeInfo();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfDisplayAttributeInfo
    STDMETHODIMP GetGUID(GUID* pguid) override;
    STDMETHODIMP GetDescription(BSTR* pbstrDesc) override;
    STDMETHODIMP GetAttributeInfo(TF_DISPLAYATTRIBUTE* pda) override;
    STDMETHODIMP SetAttributeInfo(const TF_DISPLAYATTRIBUTE* pda) override;
    STDMETHODIMP Reset() override;

private:
    std::atomic<LONG> m_refCount{1};
    TF_DISPLAYATTRIBUTE m_attr{};
};

class CangJieEnumDisplayAttributeInfo final : public IEnumTfDisplayAttributeInfo {
public:
    CangJieEnumDisplayAttributeInfo();
    ~CangJieEnumDisplayAttributeInfo();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // IEnumTfDisplayAttributeInfo
    STDMETHODIMP Clone(IEnumTfDisplayAttributeInfo** ppEnum) override;
    STDMETHODIMP Next(ULONG ulCount, ITfDisplayAttributeInfo** rgInfo, ULONG* pcFetched) override;
    STDMETHODIMP Reset() override;
    STDMETHODIMP Skip(ULONG ulCount) override;

private:
    std::atomic<LONG> m_refCount{1};
    LONG m_index{0};
};

} // namespace cangjie
