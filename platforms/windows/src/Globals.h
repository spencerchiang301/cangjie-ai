#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <msctf.h>
#include <ctffunc.h>
#include <atomic>
#include <cstdint>
#include <iterator>
#include <new>
#include <string>

namespace cangjie {

extern HINSTANCE g_hInst;
extern std::atomic<LONG> g_dllRefCount;

void DllAddRef();
void DllRelease();

// Unique COM / TSF GUIDs for CangJie AI
extern const CLSID CLSID_CangJieTextService;
extern const GUID GUID_CangJieProfile;
extern const GUID GUID_CangJieDisplayAttrInput;

// Standard Windows TSF GUIDs defined locally to avoid Windows SDK / uuid.lib link issues
extern const GUID kGuidTfCatTipKeyboard;
extern const GUID kGuidTfCatTipCapSecureMode;
extern const GUID kGuidTfCatTipCapUIElementEnabled;
extern const GUID kGuidTfCatTipCapInputModeCompartment;
extern const GUID kGuidTfCatTipCapComless;
extern const GUID kGuidTfCatTipCapImmersiveSupport;
extern const GUID kGuidTfCatTipCapSystraySupport;
extern const GUID kGuidTfCatDisplayAttributeProvider;
extern const GUID kGuidPropAttribute;
extern const GUID kGuidCompartmentKeyboardOpenClose;
extern const GUID kGuidLbiInputMode;

constexpr LANGID kLangIdZhTw = MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL); // 0x0404
constexpr wchar_t kServiceName[] = L"倉頡 AI";
constexpr wchar_t kPipeName[] = L"\\\\.\\pipe\\cangjie-ai";

std::wstring GetModuleDirectory();
std::wstring Utf8ToWide(const std::string& utf8);
std::string WideToUtf8(const std::wstring& wide);
bool IsDarkModeEnabled();

} // namespace cangjie
