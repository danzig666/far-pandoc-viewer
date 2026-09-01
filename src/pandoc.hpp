#pragma once

#include <filesystem>
#include <mutex>
#include <string>

#include "filetypes.hpp"
#include "settings.hpp"

namespace pandoc_viewer
{
struct PandocInfo
{
    std::filesystem::path executable;
    std::wstring version;
    bool available = false;
    std::wstring error;
};

struct ReaderDiscovery
{
    PandocReaderSet readers;
    bool available = false;
    std::wstring error;
};

class PandocRuntime
{
public:
    PandocInfo FindPandoc(const Settings& settings, bool refresh = false);
    ReaderDiscovery GetReaders(const PandocInfo& pandoc, unsigned long long timeoutSeconds, bool refresh = false);
    void Invalidate() noexcept;

private:
    std::mutex mutex_;
    std::wstring pandocCacheKey_;
    PandocInfo pandocCache_;
    std::wstring readerCacheKey_;
    ReaderDiscovery readerCache_;
};

PandocRuntime& RuntimePandoc();
}
