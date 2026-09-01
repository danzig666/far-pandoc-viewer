#pragma once

#include <filesystem>

namespace pandoc_viewer
{
enum class OutputFormat : unsigned long long
{
    Plain = 0,
    Markdown = 1,
};

struct Settings
{
    std::filesystem::path configuredPandoc;
    OutputFormat outputFormat = OutputFormat::Plain;
    unsigned long long timeoutSeconds = 120;
    bool diagnosticLogging = false;
};

class SettingsRepository
{
public:
    Settings Load() const;
    bool Save(const Settings& settings) const;
};

unsigned long long ClampTimeoutSeconds(unsigned long long value) noexcept;
}
