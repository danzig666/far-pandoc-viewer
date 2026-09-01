#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace pandoc_viewer
{
std::wstring Trim(std::wstring_view value);
std::string Trim(std::string_view value);
std::wstring ToLower(std::wstring_view value);
std::wstring Utf8ToWide(std::string_view value);
std::string WideToUtf8(std::wstring_view value);
std::optional<std::filesystem::path> ParseCommandLinePayload(std::wstring_view payload, std::wstring* error = nullptr);
std::filesystem::path MakeAbsolute(const std::filesystem::path& path, const std::filesystem::path& base);
std::wstring FirstLine(std::wstring_view value);
std::wstring TruncateDiagnostic(std::wstring_view value, size_t maximum = 4000);
}
