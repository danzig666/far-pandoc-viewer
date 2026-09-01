#include "logging.hpp"

#include <chrono>
#include <mutex>
#include <string>

#include <windows.h>

#include "path_utils.hpp"

namespace pandoc_viewer
{
namespace
{
std::mutex g_logMutex;
bool g_loggingEnabled = false;

std::filesystem::path TempRoot()
{
    std::wstring buffer(32768, L'\0');
    const auto length = GetTempPathW(static_cast<DWORD>(buffer.size()), buffer.data());
    if (!length || length >= buffer.size())
        return {};
    buffer.resize(length);
    return std::filesystem::path(buffer) / L"FarPandocViewer";
}
}

void SetDiagnosticLogging(const bool enabled) noexcept { g_loggingEnabled = enabled; }

std::filesystem::path LogFilePath() { return TempRoot() / L"PandocViewer.log"; }

void Log(const std::wstring_view message) noexcept
{
#if defined(_DEBUG)
    const auto debug = std::wstring(L"PandocViewer: ") + std::wstring(message) + L"\n";
    OutputDebugStringW(debug.c_str());
#endif
    if (!g_loggingEnabled)
        return;
    try
    {
        std::lock_guard lock(g_logMutex);
        const auto root = TempRoot();
        if (root.empty())
            return;
        CreateDirectoryW(root.c_str(), nullptr);

        const auto file = LogFilePath();
        const auto handle = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return;

        SYSTEMTIME time{};
        GetLocalTime(&time);
        wchar_t prefix[64]{};
        swprintf_s(prefix, L"%04u-%02u-%02u %02u:%02u:%02u.%03u ",
            time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
        const auto text = WideToUtf8(std::wstring(prefix) + std::wstring(message) + L"\r\n");
        DWORD written = 0;
        WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
        CloseHandle(handle);
    }
    catch (...)
    {
    }
}
}
