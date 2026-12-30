#include "Globals.h"

namespace cangjie {

HINSTANCE g_hInst = nullptr;
std::atomic<LONG> g_dllRefCount{0};

void DllAddRef() {
    g_dllRefCount.fetch_add(1, std::memory_order_relaxed);
}

void DllRelease() {
    g_dllRefCount.fetch_sub(1, std::memory_order_acq_rel);
}

// {7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F01}
const CLSID CLSID_CangJieTextService = {
    0x7E4A91B2, 0x5C38, 0x4F10, {0x9A, 0x6D, 0x2B, 0x8E, 0x1C, 0x4D, 0x7F, 0x01}
};

// {7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F02}
const GUID GUID_CangJieProfile = {
    0x7E4A91B2, 0x5C38, 0x4F10, {0x9A, 0x6D, 0x2B, 0x8E, 0x1C, 0x4D, 0x7F, 0x02}
};

// {7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F03}
const GUID GUID_CangJieDisplayAttrInput = {
    0x7E4A91B2, 0x5C38, 0x4F10, {0x9A, 0x6D, 0x2B, 0x8E, 0x1C, 0x4D, 0x7F, 0x03}
};

// GUID_TFCAT_TIP_KEYBOARD = {34745C63-B2F0-4784-8B67-5E12C8701A31}
const GUID kGuidTfCatTipKeyboard = {
    0x34745C63, 0xB2F0, 0x4784, {0x8B, 0x67, 0x5E, 0x12, 0xC8, 0x70, 0x1A, 0x31}
};

// GUID_TFCAT_TIPCAP_SECUREMODE = {49D2F9CE-1F5E-11D7-A6D3-00065B84435C}
const GUID kGuidTfCatTipCapSecureMode = {
    0x49D2F9CE, 0x1F5E, 0x11D7, {0xA6, 0xD3, 0x00, 0x06, 0x5B, 0x84, 0x43, 0x5C}
};

// GUID_TFCAT_TIPCAP_UIELEMENTENABLED = {49D2F9CF-1F5E-11D7-A6D3-00065B84435C}
const GUID kGuidTfCatTipCapUIElementEnabled = {
    0x49D2F9CF, 0x1F5E, 0x11D7, {0xA6, 0xD3, 0x00, 0x06, 0x5B, 0x84, 0x43, 0x5C}
};

// GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT = {CCF05DD7-4A87-11D7-A6E2-00065B84435C}
const GUID kGuidTfCatTipCapInputModeCompartment = {
    0xCCF05DD7, 0x4A87, 0x11D7, {0xA6, 0xE2, 0x00, 0x06, 0x5B, 0x84, 0x43, 0x5C}
};

// GUID_TFCAT_TIPCAP_COMLESS = {364215D9-75BC-11D7-A6EF-00065B84435C}
const GUID kGuidTfCatTipCapComless = {
    0x364215D9, 0x75BC, 0x11D7, {0xA6, 0xEF, 0x00, 0x06, 0x5B, 0x84, 0x43, 0x5C}
};

// GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT = {13A016DF-560B-46CD-947A-4C3AF1E0E35D}
const GUID kGuidTfCatTipCapImmersiveSupport = {
    0x13A016DF, 0x560B, 0x46CD, {0x94, 0x7A, 0x4C, 0x3A, 0xF1, 0xE0, 0xE3, 0x5D}
};

// GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT = {25504FB4-7BAB-4BC1-9C69-CF81890F0EF5}
const GUID kGuidTfCatTipCapSystraySupport = {
    0x25504FB4, 0x7BAB, 0x4BC1, {0x9C, 0x69, 0xCF, 0x81, 0x89, 0x0F, 0x0E, 0xF5}
};

// GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER = {046B8C80-1647-40F7-9B21-B93B81AABC1B}
const GUID kGuidTfCatDisplayAttributeProvider = {
    0x046B8C80, 0x1647, 0x40F7, {0x9B, 0x21, 0xB9, 0x3B, 0x81, 0xAA, 0xBC, 0x1B}
};

// GUID_PROP_ATTRIBUTE = {34B45670-7526-11D2-A147-00105A2799B5}
const GUID kGuidPropAttribute = {
    0x34B45670, 0x7526, 0x11D2, {0xA1, 0x47, 0x00, 0x10, 0x5A, 0x27, 0x99, 0xB5}
};

// GUID_COMPARTMENT_KEYBOARD_OPENCLOSE = {58273AAD-01BB-4164-95C6-755BA0B5162D}
const GUID kGuidCompartmentKeyboardOpenClose = {
    0x58273AAD, 0x01BB, 0x4164, {0x95, 0xC6, 0x75, 0x5B, 0xA0, 0xB5, 0x16, 0x2D}
};

// GUID_LBI_INPUTMODE = {2C77A81E-41CC-4178-A3A7-5F8A987568E6}
const GUID kGuidLbiInputMode = {
    0x2C77A81E, 0x41CC, 0x4178, {0xA3, 0xA7, 0x5F, 0x8A, 0x98, 0x75, 0x68, 0xE6}
};

std::wstring GetModuleDirectory() {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(g_hInst, buf, static_cast<DWORD>(std::size(buf)));
    if (len == 0 || len >= std::size(buf)) {
        return L"";
    }
    std::wstring path(buf, len);
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return L"";
    }
    return path.substr(0, pos);
}

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return L"";
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return L"";
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) return "";
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return "";
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

bool IsDarkModeEnabled() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    LONG rc = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &value,
        &size);
    if (rc == ERROR_SUCCESS) {
        return value == 0;
    }
    return false;
}

} // namespace cangjie
