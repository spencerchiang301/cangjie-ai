#include "Register.h"

#include <objbase.h>
#include <shlwapi.h>
#include <string>

namespace cangjie {

namespace {

bool FormatGuid(REFGUID guid, wchar_t* buf, size_t count) {
    return StringFromGUID2(guid, buf, static_cast<int>(count)) > 0;
}

bool GetDllPath(wchar_t* buf, DWORD count) {
    DWORD len = GetModuleFileNameW(g_hInst, buf, count);
    return len > 0 && len < count;
}

const GUID kRegisteredCategories[] = {
    kGuidTfCatTipKeyboard,
    kGuidTfCatTipCapSecureMode,
    kGuidTfCatTipCapUIElementEnabled,
    kGuidTfCatTipCapInputModeCompartment,
    kGuidTfCatTipCapComless,
    kGuidTfCatTipCapImmersiveSupport,
    kGuidTfCatTipCapSystraySupport,
    kGuidTfCatDisplayAttributeProvider,
};

} // namespace

bool RegisterServer() {
    wchar_t clsidStr[64] = {};
    if (!FormatGuid(CLSID_CangJieTextService, clsidStr, std::size(clsidStr))) {
        return false;
    }

    wchar_t dllPath[MAX_PATH * 2] = {};
    if (!GetDllPath(dllPath, static_cast<DWORD>(std::size(dllPath)))) {
        return false;
    }

    std::wstring clsidKeyPath = std::wstring(L"CLSID\\") + clsidStr;
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(
            HKEY_CLASSES_ROOT, clsidKeyPath.c_str(), 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }

    LONG rc = RegSetValueExW(
        hKey, nullptr, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(kServiceName),
        static_cast<DWORD>((wcslen(kServiceName) + 1) * sizeof(wchar_t)));

    HKEY hSubKey = nullptr;
    if (rc == ERROR_SUCCESS) {
        rc = RegCreateKeyExW(
            hKey, L"InprocServer32", 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hSubKey, nullptr);
    }

    if (rc == ERROR_SUCCESS) {
        rc = RegSetValueExW(
            hSubKey, nullptr, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(dllPath),
            static_cast<DWORD>((wcslen(dllPath) + 1) * sizeof(wchar_t)));
    }

    if (rc == ERROR_SUCCESS) {
        constexpr wchar_t kThreadingModel[] = L"Apartment";
        rc = RegSetValueExW(
            hSubKey, L"ThreadingModel", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(kThreadingModel),
            static_cast<DWORD>((wcslen(kThreadingModel) + 1) * sizeof(wchar_t)));
    }

    if (hSubKey) RegCloseKey(hSubKey);
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}

void UnregisterServer() {
    wchar_t clsidStr[64] = {};
    if (!FormatGuid(CLSID_CangJieTextService, clsidStr, std::size(clsidStr))) {
        return;
    }
    std::wstring clsidKeyPath = std::wstring(L"CLSID\\") + clsidStr;
    SHDeleteKeyW(HKEY_CLASSES_ROOT, clsidKeyPath.c_str());
}

bool RegisterProfiles() {
    wchar_t dllPath[MAX_PATH * 2] = {};
    if (!GetDllPath(dllPath, static_cast<DWORD>(std::size(dllPath)))) {
        return false;
    }

    ITfInputProcessorProfiles* pProfiles = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITfInputProcessorProfiles, reinterpret_cast<void**>(&pProfiles));
    if (FAILED(hr) || !pProfiles) {
        return false;
    }

    hr = pProfiles->Register(CLSID_CangJieTextService);
    if (SUCCEEDED(hr)) {
        ITfInputProcessorProfileMgr* pProfileMgr = nullptr;
        if (SUCCEEDED(pProfiles->QueryInterface(
                IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&pProfileMgr))) &&
            pProfileMgr) {
            hr = pProfileMgr->RegisterProfile(
                CLSID_CangJieTextService,
                kLangIdZhTw,
                GUID_CangJieProfile,
                kServiceName,
                static_cast<ULONG>(wcslen(kServiceName)),
                dllPath,
                static_cast<ULONG>(wcslen(dllPath)),
                0,
                nullptr,
                0,
                TRUE,
                0);
            pProfileMgr->Release();
        } else {
            hr = pProfiles->AddLanguageProfile(
                CLSID_CangJieTextService,
                kLangIdZhTw,
                GUID_CangJieProfile,
                kServiceName,
                static_cast<ULONG>(wcslen(kServiceName)),
                dllPath,
                static_cast<ULONG>(wcslen(dllPath)),
                0);
        }
    }

    pProfiles->Release();
    return SUCCEEDED(hr);
}

void UnregisterProfiles() {
    ITfInputProcessorProfiles* pProfiles = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITfInputProcessorProfiles, reinterpret_cast<void**>(&pProfiles));
    if (FAILED(hr) || !pProfiles) {
        return;
    }

    ITfInputProcessorProfileMgr* pProfileMgr = nullptr;
    if (SUCCEEDED(pProfiles->QueryInterface(
            IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&pProfileMgr))) &&
        pProfileMgr) {
        pProfileMgr->UnregisterProfile(
            CLSID_CangJieTextService, kLangIdZhTw, GUID_CangJieProfile, 0);
        pProfileMgr->Release();
    }

    pProfiles->Unregister(CLSID_CangJieTextService);
    pProfiles->Release();
}

bool RegisterCategories() {
    ITfCategoryMgr* pCategoryMgr = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITfCategoryMgr, reinterpret_cast<void**>(&pCategoryMgr));
    if (FAILED(hr) || !pCategoryMgr) {
        return false;
    }

    bool ok = true;
    for (const auto& cat : kRegisteredCategories) {
        if (FAILED(pCategoryMgr->RegisterCategory(
                CLSID_CangJieTextService, cat, CLSID_CangJieTextService))) {
            ok = false;
        }
    }

    pCategoryMgr->Release();
    return ok;
}

void UnregisterCategories() {
    ITfCategoryMgr* pCategoryMgr = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITfCategoryMgr, reinterpret_cast<void**>(&pCategoryMgr));
    if (FAILED(hr) || !pCategoryMgr) {
        return;
    }

    for (const auto& cat : kRegisteredCategories) {
        pCategoryMgr->UnregisterCategory(
            CLSID_CangJieTextService, cat, CLSID_CangJieTextService);
    }

    pCategoryMgr->Release();
}

} // namespace cangjie
