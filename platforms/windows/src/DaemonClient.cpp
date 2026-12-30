#include "DaemonClient.h"

#include <cstdio>
#include <knownfolders.h>
#include <shlobj.h>

namespace cangjie {

namespace {

bool FileExists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring GetLocalAppDataDir() {
    wchar_t* path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path)) && path) {
        std::wstring result(path);
        CoTaskMemFree(path);
        return result;
    }
    wchar_t envBuf[MAX_PATH * 2] = {};
    DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", envBuf, static_cast<DWORD>(std::size(envBuf)));
    if (len > 0 && len < std::size(envBuf)) {
        return std::wstring(envBuf, len);
    }
    return L"";
}

void AppendCodepointUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool ParseHex4(const std::string& s, size_t pos, uint16_t& val) {
    if (pos + 4 > s.size()) return false;
    uint16_t acc = 0;
    for (size_t i = 0; i < 4; ++i) {
        char c = s[pos + i];
        acc <<= 4;
        if (c >= '0' && c <= '9') acc |= static_cast<uint16_t>(c - '0');
        else if (c >= 'a' && c <= 'f') acc |= static_cast<uint16_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') acc |= static_cast<uint16_t>(c - 'A' + 10);
        else return false;
    }
    val = acc;
    return true;
}

bool ParseJsonString(const std::string& json, size_t& pos, std::string& outUtf8) {
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;
    outUtf8.clear();
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') {
            return true;
        }
        if (c == '\\') {
            if (pos >= json.size()) return false;
            char esc = json[pos++];
            switch (esc) {
                case '"':  outUtf8.push_back('"');  break;
                case '\\': outUtf8.push_back('\\'); break;
                case '/':  outUtf8.push_back('/');  break;
                case 'b':  outUtf8.push_back('\b'); break;
                case 'f':  outUtf8.push_back('\f'); break;
                case 'n':  outUtf8.push_back('\n'); break;
                case 'r':  outUtf8.push_back('\r'); break;
                case 't':  outUtf8.push_back('\t'); break;
                case 'u': {
                    uint16_t u1 = 0;
                    if (!ParseHex4(json, pos, u1)) return false;
                    pos += 4;
                    uint32_t cp = u1;
                    if (u1 >= 0xD800 && u1 <= 0xDBFF &&
                        pos + 6 <= json.size() && json[pos] == '\\' && json[pos + 1] == 'u') {
                        uint16_t u2 = 0;
                        if (ParseHex4(json, pos + 2, u2) && u2 >= 0xDC00 && u2 <= 0xDFFF) {
                            pos += 6;
                            cp = 0x10000u + ((static_cast<uint32_t>(u1 - 0xD800) << 10) |
                                             static_cast<uint32_t>(u2 - 0xDC00));
                        }
                    }
                    AppendCodepointUtf8(outUtf8, cp);
                    break;
                }
                default:
                    outUtf8.push_back(esc);
                    break;
            }
        } else {
            outUtf8.push_back(c);
        }
    }
    return false;
}

} // namespace

DaemonClient::DaemonClient() = default;

DaemonClient::~DaemonClient() {
    Disconnect();
}

void DaemonClient::EnsureStarted() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_pipe != INVALID_HANDLE_VALUE) {
        return;
    }
    ConnectLocked(true);
}

void DaemonClient::Disconnect() {
    std::lock_guard<std::mutex> lock(m_mutex);
    ClosePipeLocked();
}

void DaemonClient::ClosePipeLocked() {
    if (m_pipe != INVALID_HANDLE_VALUE) {
        CloseHandle(m_pipe);
        m_pipe = INVALID_HANDLE_VALUE;
    }
}

bool DaemonClient::IsAppContainerProcess() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    DWORD isAppContainer = 0;
    DWORD cb = sizeof(isAppContainer);
    BOOL ok = GetTokenInformation(token, TokenIsAppContainer, &isAppContainer, cb, &cb);
    CloseHandle(token);
    return ok && isAppContainer != 0;
}

std::wstring DaemonClient::FindDaemonExePath() {
    std::wstring dir = GetModuleDirectory();
    if (dir.empty()) return L"";

    // Layout 1: same directory as CangJieTSF.dll
    std::wstring sameDir = dir + L"\\cangjie-daemon.exe";
    if (FileExists(sameDir)) {
        return sameDir;
    }

    // Layout 2: parent directory (e.g. Program Files\CangJieAI\x64\CangJieTSF.dll -> ..\cangjie-daemon.exe)
    size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring parentDir = dir.substr(0, slash);
        std::wstring parentExe = parentDir + L"\\cangjie-daemon.exe";
        if (FileExists(parentExe)) {
            return parentExe;
        }
    }
    return L"";
}

bool DaemonClient::TryLaunchDaemonLocked() {
    if (IsAppContainerProcess()) {
        // Sandboxed UWP/AppContainer apps cannot launch desktop binaries directly;
        // rely on the already-running daemon started at login or by desktop apps.
        return false;
    }

    ULONGLONG now = GetTickCount64();
    if (m_lastLaunchAttemptMs != 0 && (now - m_lastLaunchAttemptMs) < 3000) {
        return false;
    }
    m_lastLaunchAttemptMs = now;

    std::wstring exePath = FindDaemonExePath();
    if (exePath.empty()) {
        return false;
    }

    std::wstring workDir;
    size_t slash = exePath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        workDir = exePath.substr(0, slash);
    }

    // Open optional log file at %LOCALAPPDATA%\cangjie-ai\daemon.log
    HANDLE hLog = INVALID_HANDLE_VALUE;
    std::wstring localAppData = GetLocalAppDataDir();
    if (!localAppData.empty()) {
        std::wstring dataDir = localAppData + L"\\cangjie-ai";
        CreateDirectoryW(dataDir.c_str(), nullptr);
        std::wstring logPath = dataDir + L"\\daemon.log";
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        hLog = CreateFileW(
            logPath.c_str(),
            FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            &sa,
            OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    BOOL inheritHandles = FALSE;
    if (hLog != INVALID_HANDLE_VALUE) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdInput = nullptr;
        si.hStdOutput = hLog;
        si.hStdError = hLog;
        inheritHandles = TRUE;
    }

    PROCESS_INFORMATION pi{};
    std::wstring cmdLine = L"\"" + exePath + L"\"";
    BOOL launched = CreateProcessW(
        exePath.c_str(),
        cmdLine.data(),
        nullptr,
        nullptr,
        inheritHandles,
        CREATE_NO_WINDOW,
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        &si,
        &pi);

    if (hLog != INVALID_HANDLE_VALUE) {
        CloseHandle(hLog);
    }
    if (!launched) {
        return false;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool DaemonClient::ConnectLocked(bool allowLaunch) {
    if (m_pipe != INVALID_HANDLE_VALUE) {
        return true;
    }

    auto tryOpen = [this]() -> DWORD {
        HANDLE h = CreateFileW(
            kPipeName,
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            m_pipe = h;
            return ERROR_SUCCESS;
        }
        return GetLastError();
    };

    DWORD err = tryOpen();
    if (err == ERROR_SUCCESS) return true;

    if (err == ERROR_PIPE_BUSY) {
        if (WaitNamedPipeW(kPipeName, 100)) {
            if (tryOpen() == ERROR_SUCCESS) return true;
        }
        return false;
    }

    if (allowLaunch && err == ERROR_FILE_NOT_FOUND) {
        if (TryLaunchDaemonLocked()) {
            // Wait briefly for the newly launched daemon to bind the Named Pipe.
            for (int i = 0; i < 12; ++i) {
                if (WaitNamedPipeW(kPipeName, 50) || tryOpen() == ERROR_SUCCESS) {
                    if (m_pipe != INVALID_HANDLE_VALUE) return true;
                    if (tryOpen() == ERROR_SUCCESS) return true;
                }
                Sleep(50);
            }
        }
    }
    return false;
}

bool DaemonClient::SendRequestLocked(const std::string& jsonLine, std::string& responseLine) {
    std::string payload = jsonLine;
    if (payload.empty() || payload.back() != '\n') {
        payload.push_back('\n');
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!ConnectLocked(attempt == 0)) {
            return false;
        }

        DWORD totalWritten = 0;
        bool writeOk = true;
        while (totalWritten < payload.size()) {
            DWORD written = 0;
            if (!WriteFile(
                    m_pipe,
                    payload.data() + totalWritten,
                    static_cast<DWORD>(payload.size() - totalWritten),
                    &written,
                    nullptr) ||
                written == 0) {
                writeOk = false;
                break;
            }
            totalWritten += written;
        }

        if (!writeOk) {
            ClosePipeLocked();
            continue;
        }

        responseLine.clear();
        char buf[4096];
        bool readOk = false;
        while (true) {
            DWORD bytesRead = 0;
            if (!ReadFile(m_pipe, buf, sizeof(buf), &bytesRead, nullptr) || bytesRead == 0) {
                break;
            }
            responseLine.append(buf, bytesRead);
            if (responseLine.find('\n') != std::string::npos) {
                readOk = true;
                break;
            }
            if (responseLine.size() > 256 * 1024) {
                break;
            }
        }

        if (readOk) {
            return true;
        }
        ClosePipeLocked();
    }
    return false;
}

std::string DaemonClient::EscapeJson(const std::string& utf8) {
    std::string out;
    out.reserve(utf8.size() + 8);
    for (unsigned char c : utf8) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20) {
                    char hex[8];
                    std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned>(c));
                    out += hex;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::vector<std::wstring> DaemonClient::ParseJsonStringArray(
    const std::string& json, const char* fieldName) {
    std::vector<std::wstring> result;
    std::string key = std::string("\"") + fieldName + "\"";

    size_t pos = json.find(key);
    if (pos == std::string::npos) return result;
    pos += key.size();

    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == ':')) {
        ++pos;
    }
    if (pos >= json.size() || json[pos] != '[') {
        return result;
    }
    ++pos;

    while (pos < json.size()) {
        while (pos < json.size() &&
               (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' ||
                json[pos] == '\n' || json[pos] == ',')) {
            ++pos;
        }
        if (pos >= json.size() || json[pos] == ']') {
            break;
        }
        if (json[pos] != '"') {
            break;
        }
        std::string itemUtf8;
        if (!ParseJsonString(json, pos, itemUtf8)) {
            break;
        }
        result.push_back(Utf8ToWide(itemUtf8));
    }
    return result;
}

SmartQueryResult DaemonClient::QuerySmart(
    const std::string& code, const std::wstring& prevChar, int limit) {
    SmartQueryResult res;
    if (code.empty()) return res;

    std::string req = "{\"type\":\"query_smart\",\"code\":\"" + EscapeJson(code) +
                      "\",\"limit\":" + std::to_string(limit);
    if (!prevChar.empty()) {
        req += ",\"prev_char\":\"" + EscapeJson(WideToUtf8(prevChar)) + "\"";
    }
    req += "}";

    std::string resp;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!SendRequestLocked(req, resp)) {
            return res;
        }
    }

    res.exact = ParseJsonStringArray(resp, "exact");
    res.prefix = ParseJsonStringArray(resp, "prefix");
    return res;
}

std::vector<std::wstring> DaemonClient::Predict(const std::wstring& context, int limit) {
    if (context.empty()) return {};

    std::string req = "{\"type\":\"predict\",\"context\":\"" +
                      EscapeJson(WideToUtf8(context)) +
                      "\",\"limit\":" + std::to_string(limit) + "}";

    std::string resp;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!SendRequestLocked(req, resp)) {
            return {};
        }
    }
    return ParseJsonStringArray(resp, "candidates");
}

void DaemonClient::RecordCommit(
    const std::string& code, const std::wstring& text, const std::wstring& context) {
    if (text.empty()) return;

    std::string req = "{\"type\":\"record_commit\",\"text\":\"" +
                      EscapeJson(WideToUtf8(text)) +
                      "\",\"context\":\"" + EscapeJson(WideToUtf8(context)) + "\"";
    if (!code.empty()) {
        req += ",\"code\":\"" + EscapeJson(code) + "\"";
    }
    req += "}";

    std::string resp;
    std::lock_guard<std::mutex> lock(m_mutex);
    SendRequestLocked(req, resp);
}

} // namespace cangjie
