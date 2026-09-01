#include "win32_error.hpp"

#include <vector>

namespace pandoc_viewer
{
std::wstring FormatWin32Error(const DWORD error)
{
    if (!error)
        return L"No error";

    wchar_t* raw = nullptr;
    const auto length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, 0, reinterpret_cast<wchar_t*>(&raw), 0, nullptr);
    if (!length || !raw)
        return L"Windows error " + std::to_wstring(error);

    std::wstring message(raw, length);
    LocalFree(raw);
    while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n' || message.back() == L' '))
        message.pop_back();
    return message + L" (error " + std::to_wstring(error) + L")";
}
}
