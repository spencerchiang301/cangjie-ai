#pragma once

#include "Globals.h"

#include <mutex>
#include <string>
#include <vector>

namespace cangjie {

struct SmartQueryResult {
    std::vector<std::wstring> exact;
    std::vector<std::wstring> prefix;
};

class DaemonClient {
public:
    DaemonClient();
    ~DaemonClient();

    DaemonClient(const DaemonClient&) = delete;
    DaemonClient& operator=(const DaemonClient&) = delete;

    void EnsureStarted();
    void Disconnect();

    SmartQueryResult QuerySmart(const std::string& code, const std::wstring& prevChar, int limit = 9);
    std::vector<std::wstring> Predict(const std::wstring& context, int limit = 7);
    void RecordCommit(const std::string& code, const std::wstring& text, const std::wstring& context);

private:
    bool ConnectLocked(bool allowLaunch);
    void ClosePipeLocked();
    bool TryLaunchDaemonLocked();
    bool SendRequestLocked(const std::string& jsonLine, std::string& responseLine);

    static bool IsAppContainerProcess();
    static std::wstring FindDaemonExePath();
    static std::string EscapeJson(const std::string& utf8);
    static std::vector<std::wstring> ParseJsonStringArray(const std::string& json, const char* fieldName);

    std::mutex m_mutex;
    HANDLE m_pipe{INVALID_HANDLE_VALUE};
    ULONGLONG m_lastLaunchAttemptMs{0};
};

} // namespace cangjie
