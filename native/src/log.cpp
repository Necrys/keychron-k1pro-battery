#include "log.h"

#include <windows.h>

#include <fstream>
#include <mutex>
#include <sstream>

namespace {

std::mutex g_logMutex;
std::wstring g_logDir;
std::wstring g_logPath;

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring Timestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buffer[64]{};
    swprintf_s(buffer, L"%04u-%02u-%02u %02u:%02u:%02u.%03u",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buffer;
}

void WriteLine(const std::string& line) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logPath.empty()) {
        return;
    }
    std::ofstream out(g_logPath, std::ios::app);
    if (!out) {
        return;
    }
    out << WideToUtf8(Timestamp()) << " " << line << "\n";
}

std::wstring ExeDirectory() {
    wchar_t path[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, path, MAX_PATH) > 0) {
        std::wstring exe = path;
        const size_t pos = exe.find_last_of(L"\\/");
        if (pos != std::wstring::npos) {
            return exe.substr(0, pos);
        }
    }
    return L".";
}

bool TrySetLogPath(const std::wstring& directory) {
    CreateDirectoryW(directory.c_str(), nullptr);
    const std::wstring path = directory + L"\\native.log";
    std::ofstream test(path, std::ios::app);
    if (!test) {
        return false;
    }
    g_logDir = directory;
    g_logPath = path;
    return true;
}

}  // namespace

void LogInit() {
    wchar_t* localAppData = nullptr;
    size_t length = 0;
    _wdupenv_s(&localAppData, &length, L"LOCALAPPDATA");
    if (localAppData != nullptr) {
        TrySetLogPath(std::wstring(localAppData) + L"\\KeychronK1ProBattery");
        free(localAppData);
    }
    if (g_logPath.empty()) {
        TrySetLogPath(ExeDirectory());
    }
    LogInfo(L"=== KeychronBattery native log started ===");
}

void LogInfo(const std::wstring& message) {
    WriteLine(WideToUtf8(message));
}

void LogInfo(const std::string& message) {
    WriteLine(message);
}

std::wstring GetLogDirectory() {
    return g_logDir;
}

std::wstring GetLogPath() {
    return g_logPath;
}
