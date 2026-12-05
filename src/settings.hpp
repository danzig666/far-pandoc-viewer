#pragma once

#include <filesystem>

namespace pandoc_viewer
{
enum class OutputFormat : unsigned long long
{
    Plain = 0,
    Markdown = 1,
};

// Which converter runs. Auto prefers the in-process Weavon library when
// weavon_c.dll is present and otherwise uses pandoc.exe.
enum class ConversionEngine : unsigned long long
{
    Auto = 0,
    Pandoc = 1,
    Weavon = 2,
};

struct Settings
{
    std::filesystem::path configuredPandoc;
    OutputFormat outputFormat = OutputFormat::Plain;
    ConversionEngine engine = ConversionEngine::Auto;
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
