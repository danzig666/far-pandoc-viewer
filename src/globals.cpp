#include "globals.hpp"

#include <array>
#include <stdexcept>

#include "guid.hpp"

namespace pandoc_viewer
{
namespace
{
PluginStartupInfo g_startup{};
FARSTANDARDFUNCTIONS g_fsf{};
std::filesystem::path g_modulePath;
bool g_ready = false;

constexpr std::array<const wchar_t*, MCount> kFallbackMessages{
    L"View with Pandoc",
    L"Pandoc Viewer",
    L"Pandoc Viewer settings",
    L"Pandoc executable:",
    L"&Browse...",
    L"Output format",
    L"&Plain text",
    L"Pandoc &Markdown",
    L"Timeout (seconds):",
    L"Enable diagnostic &logging",
    L"&Test",
    L"OK",
    L"Cancel",
    L"Pandoc Viewer",
    L"Pandoc Viewer",
    L"OK",
    L"Conversion engine",
    L"&Automatic (Weavon library if present, else Pandoc)",
    L"Pandoc e&xecutable only",
    L"&Weavon library only",
};

void AppendWrappedLines(
    std::vector<std::wstring>& output,
    const std::wstring_view text,
    const size_t maximumLines = 20,
    const size_t maximumWidth = 96)
{
    size_t position = 0;
    bool exhausted = false;
    while (position <= text.size() && output.size() < maximumLines)
    {
        const auto newline = text.find_first_of(L"\r\n", position);
        auto line = std::wstring(text.substr(position,
            newline == std::wstring_view::npos ? text.size() - position : newline - position));
        if (line.empty())
        {
            output.emplace_back();
        }
        else
        {
            while (line.size() > maximumWidth && output.size() < maximumLines)
            {
                auto split = line.rfind(L' ', maximumWidth);
                if (split == std::wstring::npos || split == 0)
                    split = maximumWidth;
                output.emplace_back(line.substr(0, split));
                line.erase(0, split);
                while (!line.empty() && line.front() == L' ')
                    line.erase(line.begin());
            }
            if (output.size() < maximumLines)
                output.emplace_back(std::move(line));
        }

        if (newline == std::wstring_view::npos)
        {
            exhausted = true;
            break;
        }
        position = newline + 1;
        if (text[newline] == L'\r' && position < text.size() && text[position] == L'\n')
            ++position;
    }
    if (!exhausted && position < text.size())
        output.emplace_back(L"[additional diagnostic text omitted]");
}
}

void SetStartupInfo(const PluginStartupInfo& startup)
{
    g_startup = startup;
    if (startup.FSF)
    {
        g_fsf = *startup.FSF;
        g_startup.FSF = &g_fsf;
    }
    if (startup.ModuleName)
    {
        g_modulePath = startup.ModuleName;
        g_startup.ModuleName = g_modulePath.c_str();
    }
    g_ready = true;
}

void ClearStartupInfo() noexcept
{
    g_startup = {};
    g_fsf = {};
    g_modulePath.clear();
    g_ready = false;
}

bool IsFarReady() noexcept { return g_ready; }

const PluginStartupInfo& FarInfo()
{
    if (!g_ready)
        throw std::logic_error("Far startup information is unavailable");
    return g_startup;
}

const FARSTANDARDFUNCTIONS& FarStandardFunctions()
{
    if (!g_ready || !g_startup.FSF)
        throw std::logic_error("Far standard functions are unavailable");
    return g_fsf;
}

const std::filesystem::path& PluginModulePath() { return g_modulePath; }

std::filesystem::path PluginDirectory()
{
    return g_modulePath.empty() ? std::filesystem::path{} : g_modulePath.parent_path();
}

const wchar_t* GetMessage(const MessageId id) noexcept
{
    const auto index = static_cast<size_t>(id);
    if (index >= kFallbackMessages.size())
        return L"";
    if (g_ready && g_startup.GetMsg)
    {
        if (const auto* value = g_startup.GetMsg(&kPluginGuid, static_cast<intptr_t>(id)))
            return value;
    }
    return kFallbackMessages[index];
}

void ShowMessage(const std::wstring_view title, const std::vector<std::wstring>& lines, const bool warning) noexcept
{
    try
    {
        if (!g_ready || !g_startup.Message)
            return;
        std::vector<std::wstring> storage;
        storage.reserve(lines.size() + 2);
        storage.emplace_back(title);
        storage.insert(storage.end(), lines.begin(), lines.end());
        storage.emplace_back(GetMessage(MOkButton));

        std::vector<const wchar_t*> items;
        items.reserve(storage.size());
        for (const auto& item : storage)
            items.push_back(item.c_str());

        auto flags = FMSG_LEFTALIGN;
        if (warning)
            flags |= FMSG_WARNING;
        g_startup.Message(&kPluginGuid, &kMessageGuid, flags, L"Contents", items.data(), items.size(), 1);
    }
    catch (...)
    {
    }
}

void ShowError(const std::wstring_view summary, const std::wstring_view details) noexcept
{
    std::vector<std::wstring> lines;
    lines.emplace_back(summary);
    if (!details.empty())
    {
        lines.emplace_back(L"");
        AppendWrappedLines(lines, details);
    }
    ShowMessage(GetMessage(MErrorTitle), lines, true);
}
}
