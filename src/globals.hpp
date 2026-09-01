#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <plugin.hpp>

#include "messages.hpp"

namespace pandoc_viewer
{
void SetStartupInfo(const PluginStartupInfo& startup);
void ClearStartupInfo() noexcept;
bool IsFarReady() noexcept;
const PluginStartupInfo& FarInfo();
const FARSTANDARDFUNCTIONS& FarStandardFunctions();
const std::filesystem::path& PluginModulePath();
std::filesystem::path PluginDirectory();
const wchar_t* GetMessage(MessageId id) noexcept;

void ShowMessage(std::wstring_view title, const std::vector<std::wstring>& lines, bool warning = false) noexcept;
void ShowError(std::wstring_view summary, std::wstring_view details = {}) noexcept;
}
