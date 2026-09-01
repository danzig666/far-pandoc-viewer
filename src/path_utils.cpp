#include "path_utils.hpp"

#include <algorithm>
#include <cwctype>
#include <stdexcept>

#include <windows.h>

namespace pandoc_viewer
{
std::wstring Trim(const std::wstring_view value)
{
    size_t first = 0;
    while (first < value.size() && iswspace(value[first]))
        ++first;
    size_t last = value.size();
    while (last > first && iswspace(value[last - 1]))
        --last;
    return std::wstring(value.substr(first, last - first));
}

std::string Trim(const std::string_view value)
{
    size_t first = 0;
    while (first < value.size() && static_cast<unsigned char>(value[first]) <= ' ')
        ++first;
    size_t last = value.size();
    while (last > first && static_cast<unsigned char>(value[last - 1]) <= ' ')
        --last;
    return std::string(value.substr(first, last - first));
}

std::wstring ToLower(const std::wstring_view value)
{
    std::wstring result(value);
    std::transform(result.begin(), result.end(), result.begin(), [](const wchar_t c) {
        return static_cast<wchar_t>(towlower(c));
    });
    return result;
}

std::wstring Utf8ToWide(const std::string_view value)
{
    if (value.empty())
        return {};
    const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (!count)
    {
        const auto fallbackCount = MultiByteToWideChar(CP_ACP, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
        std::wstring fallback(static_cast<size_t>(fallbackCount), L'\0');
        if (fallbackCount)
            MultiByteToWideChar(CP_ACP, 0, value.data(), static_cast<int>(value.size()), fallback.data(), fallbackCount);
        return fallback;
    }
    std::wstring result(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(), count);
    return result;
}

std::string WideToUtf8(const std::wstring_view value)
{
    if (value.empty())
        return {};
    const auto count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (!count)
        throw std::runtime_error("Unable to encode UTF-16 as UTF-8");
    std::string result(static_cast<size_t>(count), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(), count, nullptr, nullptr);
    return result;
}

std::optional<std::filesystem::path> ParseCommandLinePayload(const std::wstring_view payload, std::wstring* error)
{
    auto text = Trim(payload);
    if (text.empty())
    {
        if (error) *error = L"No document path was supplied. Usage: pview:\"C:\\path\\document.docx\"";
        return std::nullopt;
    }

    if (text.front() != L'"')
        return std::filesystem::path(text);

    const auto closing = text.find(L'"', 1);
    if (closing == std::wstring::npos)
    {
        if (error) *error = L"The quoted document path has no closing quote.";
        return std::nullopt;
    }
    if (!Trim(std::wstring_view(text).substr(closing + 1)).empty())
    {
        if (error) *error = L"Unexpected text follows the quoted document path.";
        return std::nullopt;
    }
    const auto path = text.substr(1, closing - 1);
    if (path.empty())
    {
        if (error) *error = L"The document path is empty.";
        return std::nullopt;
    }
    return std::filesystem::path(path);
}

std::filesystem::path MakeAbsolute(const std::filesystem::path& path, const std::filesystem::path& base)
{
    if (path.is_absolute())
        return path.lexically_normal();
    return (base / path).lexically_normal();
}

std::wstring FirstLine(const std::wstring_view value)
{
    const auto end = value.find_first_of(L"\r\n");
    return Trim(value.substr(0, end));
}

std::wstring TruncateDiagnostic(const std::wstring_view value, const size_t maximum)
{
    auto result = Trim(value);
    if (result.size() <= maximum)
        return result;
    result.resize(maximum);
    result += L"\n[diagnostic truncated]";
    return result;
}
}
