#include "DisplayAttribute.h"

#include <oleauto.h>

namespace cangjie {

namespace {

TF_DISPLAYATTRIBUTE MakeDefaultInputAttr() {
    TF_DISPLAYATTRIBUTE attr{};
    attr.crText.type = TF_CT_NONE;
    attr.crBk.type = TF_CT_NONE;
    attr.lsStyle = TF_LS_DOT;
    attr.fBoldLine = FALSE;
    attr.crLine.type = TF_CT_NONE;
    attr.bAttr = TF_ATTR_INPUT;
    return attr;
}

} // namespace

CangJieDisplayAttributeInfo::CangJieDisplayAttributeInfo()
    : m_attr(MakeDefaultInputAttr()) {
    DllAddRef();
}

CangJieDisplayAttributeInfo::~CangJieDisplayAttributeInfo() {
    DllRelease();
}

STDMETHODIMP CangJieDisplayAttributeInfo::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_INVALIDARG;
    *ppvObj = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfDisplayAttributeInfo)) {
        *ppvObj = static_cast<ITfDisplayAttributeInfo*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CangJieDisplayAttributeInfo::AddRef() {
    return static_cast<ULONG>(m_refCount.fetch_add(1, std::memory_order_relaxed) + 1);
}

STDMETHODIMP_(ULONG) CangJieDisplayAttributeInfo::Release() {
    LONG ref = m_refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (ref == 0) {
        delete this;
    }
    return static_cast<ULONG>(ref);
}

STDMETHODIMP CangJieDisplayAttributeInfo::GetGUID(GUID* pguid) {
    if (!pguid) return E_INVALIDARG;
    *pguid = GUID_CangJieDisplayAttrInput;
    return S_OK;
}

STDMETHODIMP CangJieDisplayAttributeInfo::GetDescription(BSTR* pbstrDesc) {
    if (!pbstrDesc) return E_INVALIDARG;
    *pbstrDesc = SysAllocString(L"倉頡 AI 組字字根");
    return *pbstrDesc ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CangJieDisplayAttributeInfo::GetAttributeInfo(TF_DISPLAYATTRIBUTE* pda) {
    if (!pda) return E_INVALIDARG;
    *pda = m_attr;
    return S_OK;
}

STDMETHODIMP CangJieDisplayAttributeInfo::SetAttributeInfo(const TF_DISPLAYATTRIBUTE* pda) {
    if (!pda) return E_INVALIDARG;
    m_attr = *pda;
    return S_OK;
}

STDMETHODIMP CangJieDisplayAttributeInfo::Reset() {
    m_attr = MakeDefaultInputAttr();
    return S_OK;
}

// ── Enumerator ──────────────────────────────────────────────────────────────

CangJieEnumDisplayAttributeInfo::CangJieEnumDisplayAttributeInfo() {
    DllAddRef();
}

CangJieEnumDisplayAttributeInfo::~CangJieEnumDisplayAttributeInfo() {
    DllRelease();
}

STDMETHODIMP CangJieEnumDisplayAttributeInfo::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_INVALIDARG;
    *ppvObj = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IEnumTfDisplayAttributeInfo)) {
        *ppvObj = static_cast<IEnumTfDisplayAttributeInfo*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CangJieEnumDisplayAttributeInfo::AddRef() {
    return static_cast<ULONG>(m_refCount.fetch_add(1, std::memory_order_relaxed) + 1);
}

STDMETHODIMP_(ULONG) CangJieEnumDisplayAttributeInfo::Release() {
    LONG ref = m_refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (ref == 0) {
        delete this;
    }
    return static_cast<ULONG>(ref);
}

STDMETHODIMP CangJieEnumDisplayAttributeInfo::Clone(IEnumTfDisplayAttributeInfo** ppEnum) {
    if (!ppEnum) return E_INVALIDARG;
    auto* clone = new (std::nothrow) CangJieEnumDisplayAttributeInfo();
    if (!clone) return E_OUTOFMEMORY;
    clone->m_index = m_index;
    *ppEnum = clone;
    return S_OK;
}

STDMETHODIMP CangJieEnumDisplayAttributeInfo::Next(
    ULONG ulCount, ITfDisplayAttributeInfo** rgInfo, ULONG* pcFetched) {
    if (ulCount > 0 && !rgInfo) return E_INVALIDARG;
    ULONG fetched = 0;
    while (fetched < ulCount && m_index < 1) {
        auto* info = new (std::nothrow) CangJieDisplayAttributeInfo();
        if (!info) return E_OUTOFMEMORY;
        rgInfo[fetched++] = info;
        ++m_index;
    }
    if (pcFetched) *pcFetched = fetched;
    return (fetched == ulCount) ? S_OK : S_FALSE;
}

STDMETHODIMP CangJieEnumDisplayAttributeInfo::Reset() {
    m_index = 0;
    return S_OK;
}

STDMETHODIMP CangJieEnumDisplayAttributeInfo::Skip(ULONG ulCount) {
    if (ulCount > 0 && m_index == 0) {
        m_index = 1;
        return (ulCount == 1) ? S_OK : S_FALSE;
    }
    return (ulCount == 0) ? S_OK : S_FALSE;
}

} // namespace cangjie
