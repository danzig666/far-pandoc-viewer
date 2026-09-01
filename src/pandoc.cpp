#include "pandoc.hpp"

#include <algorithm>
#include <system_error>
#include <vector>

#include <windows.h>

#include "globals.hpp"
#include "path_utils.hpp"
#include "process.hpp"
#include "win32_error.hpp"

namespace pandoc_viewer
{
namespace
{
bool IsExecutableFile(const std::filesystem::path& path)
{
    if (path.empty())
        return false;
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::filesystem::path SearchPathForPandoc()
{
    std::wstring buffer(32768, L'\0');
    const auto length = SearchPathW(nullptr, L"pandoc.exe", nullptr,
        static_cast<DWORD>(buffer.size()), buffer.data(), nullptr);
    if (!length || length >= buffer.size())
        return {};
    buffer.resize(length);
    return std::filesystem::path(buffer);
}

DWORD TimeoutMilliseconds(const unsigned long long seconds)
{
    const auto clamped = ClampTimeoutSeconds(seconds);
    return static_cast<DWORD>(clamped * 1000ULL);
}

PandocInfo DiscoverPandoc(const Settings& settings)
{
    PandocInfo info;
    std::vector<std::filesystem::path> candidates;

    if (!settings.configuredPandoc.empty())
    {
        auto configured = settings.configuredPandoc;
        if (configured.is_relative() && !PluginDirectory().empty())
            configured = PluginDirectory() / configured;
        info.executable = configured.lexically_normal();
        if (!IsExecutableFile(info.executable))
        {
            info.error = L"The configured Pandoc executable does not exist or is not a file:\n" + info.executable.wstring();
            return info;
        }
    }
    else
    {
        const auto directory = PluginDirectory();
        if (!directory.empty())
        {
            candidates.emplace_back(directory / L"pandoc.exe");
            candidates.emplace_back(directory / L"bin" / L"pandoc.exe");
        }
        candidates.emplace_back(SearchPathForPandoc());
        for (const auto& candidate : candidates)
        {
            if (IsExecutableFile(candidate))
            {
                info.executable = candidate;
                break;
            }
        }
        if (info.executable.empty())
        {
            info.error =
                L"Pandoc was not found.\n\nConfigure its location in:\n"
                L"F9 -> Options -> Plugins configuration -> Pandoc Viewer\n\n"
                L"or add pandoc.exe to PATH.";
            return info;
        }
    }

    const auto timeout = std::min<DWORD>(TimeoutMilliseconds(settings.timeoutSeconds), 30000);
    const auto version = RunProcess(info.executable, {L"--version"}, timeout);
    if (!version.started)
    {
        info.error = L"Pandoc could not be started:\n" + FormatWin32Error(version.win32Error);
        return info;
    }
    if (version.timedOut)
    {
        info.error = L"Pandoc did not respond to --version before the timeout.";
        return info;
    }
    if (version.exitCode != 0)
    {
        info.error = L"Pandoc --version failed with exit code " + std::to_wstring(version.exitCode) + L".\n" +
            TruncateDiagnostic(Utf8ToWide(version.stderrUtf8));
        return info;
    }

    info.version = FirstLine(Utf8ToWide(version.stdoutUtf8));
    info.available = true;
    return info;
}
}

PandocInfo PandocRuntime::FindPandoc(const Settings& settings, const bool refresh)
{
    std::lock_guard lock(mutex_);
    const auto key = settings.configuredPandoc.wstring() + L"|" + std::to_wstring(settings.timeoutSeconds);
    if (!refresh && key == pandocCacheKey_)
        return pandocCache_;

    pandocCache_ = DiscoverPandoc(settings);
    pandocCacheKey_ = key;
    if (readerCacheKey_ != ToLower(pandocCache_.executable.wstring()))
    {
        readerCacheKey_.clear();
        readerCache_ = {};
    }
    return pandocCache_;
}

ReaderDiscovery PandocRuntime::GetReaders(
    const PandocInfo& pandoc, const unsigned long long timeoutSeconds, const bool refresh)
{
    std::lock_guard lock(mutex_);
    const auto key = ToLower(pandoc.executable.wstring());
    if (!refresh && key == readerCacheKey_)
        return readerCache_;

    ReaderDiscovery discovery;
    if (!pandoc.available)
    {
        discovery.error = pandoc.error;
    }
    else
    {
        const auto process = RunProcess(pandoc.executable, {L"--list-input-formats"}, TimeoutMilliseconds(timeoutSeconds));
        if (!process.started)
            discovery.error = L"Pandoc could not be started: " + FormatWin32Error(process.win32Error);
        else if (process.timedOut)
            discovery.error = L"Pandoc timed out while listing input formats.";
        else if (process.exitCode != 0)
            discovery.error = L"Pandoc could not list its input formats:\n" + TruncateDiagnostic(Utf8ToWide(process.stderrUtf8));
        else
        {
            discovery.readers = ParsePandocFormatList(process.stdoutUtf8);
            discovery.available = !discovery.readers.empty();
            if (!discovery.available)
                discovery.error = L"Pandoc returned an empty input-format list.";
        }
    }

    readerCacheKey_ = key;
    readerCache_ = discovery;
    return readerCache_;
}

void PandocRuntime::Invalidate() noexcept
{
    std::lock_guard lock(mutex_);
    pandocCacheKey_.clear();
    pandocCache_ = {};
    readerCacheKey_.clear();
    readerCache_ = {};
}

PandocRuntime& RuntimePandoc()
{
    static PandocRuntime runtime;
    return runtime;
}
}
