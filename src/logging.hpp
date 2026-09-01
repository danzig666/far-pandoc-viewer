#pragma once

#include <filesystem>
#include <string_view>

namespace pandoc_viewer
{
void SetDiagnosticLogging(bool enabled) noexcept;
void Log(std::wstring_view message) noexcept;
std::filesystem::path LogFilePath();
}
