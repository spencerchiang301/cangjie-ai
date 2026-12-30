#include "Globals.h"
#include "Register.h"
#include "TextService.h"

#include <new>

namespace cangjie {

class CangJieClassFactory final : public IClassFactory {
public:
    CangJieClassFactory() { DllAddRef(); }
    ~CangJieClassFactory() { DllRelease(); }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override {
        if (!ppvObj) return E_INVALIDARG;
        *ppvObj = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppvObj = static_cast<IClassFactory*>(this);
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

    STDMETHODIMP CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppvObj) override {
        if (!ppvObj) return E_INVALIDARG;
        *ppvObj = nullptr;
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;

        auto* service = new (std::nothrow) CangJieTextService();
        if (!service) return E_OUTOFMEMORY;

        HRESULT hr = service->QueryInterface(riid, ppvObj);
        service->Release();
        return hr;
    }

    STDMETHODIMP LockServer(BOOL fLock) override {
        if (fLock) {
            DllAddRef();
        } else {
            DllRelease();
        }
        return S_OK;
    }

private:
    std::atomic<LONG> m_refCount{1};
};

} // namespace cangjie

BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD dwReason, LPVOID /*lpReserved*/) {
    if (dwReason == DLL_PROCESS_ATTACH) {
        cangjie::g_hInst = hInstance;
        DisableThreadLibraryCalls(hInstance);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_INVALIDARG;
    *ppvObj = nullptr;
    if (!IsEqualCLSID(rclsid, cangjie::CLSID_CangJieTextService)) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    auto* factory = new (std::nothrow) cangjie::CangJieClassFactory();
    if (!factory) return E_OUTOFMEMORY;

    HRESULT hr = factory->QueryInterface(riid, ppvObj);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow() {
    return cangjie::g_dllRefCount.load(std::memory_order_acquire) == 0 ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer() {
    bool comInit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    bool ok = cangjie::RegisterServer() &&
              cangjie::RegisterProfiles() &&
              cangjie::RegisterCategories();
    if (comInit) {
        CoUninitialize();
    }
    return ok ? S_OK : E_FAIL;
}

STDAPI DllUnregisterServer() {
    bool comInit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    cangjie::UnregisterCategories();
    cangjie::UnregisterProfiles();
    cangjie::UnregisterServer();
    if (comInit) {
        CoUninitialize();
    }
    return S_OK;
}
