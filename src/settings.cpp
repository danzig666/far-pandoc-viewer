#include "settings.hpp"

#include <plugin.hpp>

#include "globals.hpp"
#include "guid.hpp"

namespace pandoc_viewer
{
namespace
{
class SettingsHandle
{
public:
    SettingsHandle()
    {
        FarSettingsCreate create{sizeof(create), kPluginGuid, INVALID_HANDLE_VALUE};
        if (FarInfo().SettingsControl &&
            FarInfo().SettingsControl(INVALID_HANDLE_VALUE, SCTL_CREATE, PSL_ROAMING, &create))
            handle_ = create.Handle;
    }

    ~SettingsHandle()
    {
        if (handle_)
            FarInfo().SettingsControl(handle_, SCTL_FREE, 0, nullptr);
    }

    SettingsHandle(const SettingsHandle&) = delete;
    SettingsHandle& operator=(const SettingsHandle&) = delete;
    [[nodiscard]] HANDLE get() const noexcept { return handle_; }
    [[nodiscard]] explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    HANDLE handle_ = nullptr;
};

std::wstring GetString(const HANDLE handle, const wchar_t* name)
{
    FarSettingsItem item{sizeof(item), 0, name, FST_STRING, {}};
    if (FarInfo().SettingsControl(handle, SCTL_GET, 0, &item) && item.String)
        return item.String;
    return {};
}

unsigned long long GetNumber(const HANDLE handle, const wchar_t* name, const unsigned long long fallback)
{
    FarSettingsItem item{sizeof(item), 0, name, FST_QWORD, {}};
    if (FarInfo().SettingsControl(handle, SCTL_GET, 0, &item))
        return item.Number;
    return fallback;
}

bool SetString(const HANDLE handle, const wchar_t* name, const std::wstring& value)
{
    FarSettingsItem item{sizeof(item), 0, name, FST_STRING, {}};
    item.String = value.c_str();
    return FarInfo().SettingsControl(handle, SCTL_SET, 0, &item) != 0;
}

bool SetNumber(const HANDLE handle, const wchar_t* name, const unsigned long long value)
{
    FarSettingsItem item{sizeof(item), 0, name, FST_QWORD, {}};
    item.Number = value;
    return FarInfo().SettingsControl(handle, SCTL_SET, 0, &item) != 0;
}
}

unsigned long long ClampTimeoutSeconds(const unsigned long long value) noexcept
{
    if (value < 5) return 5;
    if (value > 3600) return 3600;
    return value;
}

Settings SettingsRepository::Load() const
{
    Settings settings;
    if (!IsFarReady() || !FarInfo().SettingsControl)
        return settings;

    SettingsHandle handle;
    if (!handle)
        return settings;

    settings.configuredPandoc = GetString(handle.get(), L"PandocPath");
    const auto format = GetNumber(handle.get(), L"OutputFormat", 0);
    settings.outputFormat = format == 1 ? OutputFormat::Markdown : OutputFormat::Plain;
    const auto engine = GetNumber(handle.get(), L"Engine", 0);
    settings.engine = engine == 1 ? ConversionEngine::Pandoc
        : engine == 2 ? ConversionEngine::Weavon : ConversionEngine::Auto;
    settings.timeoutSeconds = ClampTimeoutSeconds(GetNumber(handle.get(), L"TimeoutSeconds", 120));
    settings.diagnosticLogging = GetNumber(handle.get(), L"DiagnosticLogging", 0) != 0;
    return settings;
}

bool SettingsRepository::Save(const Settings& settings) const
{
    if (!IsFarReady() || !FarInfo().SettingsControl)
        return false;
    SettingsHandle handle;
    if (!handle)
        return false;

    bool success = true;
    success &= SetString(handle.get(), L"PandocPath", settings.configuredPandoc.wstring());
    success &= SetNumber(handle.get(), L"OutputFormat", static_cast<unsigned long long>(settings.outputFormat));
    success &= SetNumber(handle.get(), L"Engine", static_cast<unsigned long long>(settings.engine));
    success &= SetNumber(handle.get(), L"TimeoutSeconds", ClampTimeoutSeconds(settings.timeoutSeconds));
    success &= SetNumber(handle.get(), L"DiagnosticLogging", settings.diagnosticLogging ? 1 : 0);
    return success;
}
}
