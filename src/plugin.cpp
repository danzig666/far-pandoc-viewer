#include "plugin.hpp"

#include <filesystem>
#include <string>

#include "globals.hpp"
#include "guid.hpp"
#include "logging.hpp"
#include "pandoc.hpp"
#include "path_utils.hpp"
#include "settings_dialog.hpp"
#include "viewer.hpp"

namespace
{
using namespace pandoc_viewer;

void ReportUnexpectedException()
{
    ShowError(L"An unexpected plugin error occurred.", L"The operation was cancelled to keep Far Manager stable.");
}

std::filesystem::path ResolveCommandPath(const std::filesystem::path& input)
{
    if (input.is_absolute())
        return input;
    auto base = CurrentPanelDirectory();
    if (base.empty())
    {
        std::error_code error;
        base = std::filesystem::current_path(error);
    }
    return MakeAbsolute(input, base);
}
}

extern "C" BOOL WINAPI DllMain(const HINSTANCE instance, const DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(instance);
    return TRUE;
}

extern "C" void WINAPI GetGlobalInfoW(GlobalInfo* info)
{
    if (!info)
        return;
    try
    {
        info->StructSize = sizeof(*info);
        info->MinFarVersion = MAKEFARVERSION(3, 0, 0, 6000, VS_RELEASE);
        info->Version = MAKEFARVERSION(0, 2, 0, 0, VS_RELEASE);
        info->Guid = pandoc_viewer::kPluginGuid;
        info->Title = L"Pandoc Viewer";
        info->Description = L"View Pandoc-supported documents in Far Manager's internal viewer";
        info->Author = L"Pandoc Viewer contributors";
        info->Instance = nullptr;
    }
    catch (...)
    {
    }
}

extern "C" void WINAPI SetStartupInfoW(const PluginStartupInfo* info)
{
    if (!info)
        return;
    try
    {
        pandoc_viewer::SetStartupInfo(*info);
        pandoc_viewer::Log(L"plugin loaded");
    }
    catch (...)
    {
    }
}

extern "C" void WINAPI GetPluginInfoW(PluginInfo* info)
{
    if (!info)
        return;
    try
    {
        static const wchar_t* pluginMenu[1];
        static const wchar_t* configMenu[1];
        pluginMenu[0] = pandoc_viewer::GetMessage(pandoc_viewer::MViewWithPandoc);
        configMenu[0] = pandoc_viewer::GetMessage(pandoc_viewer::MConfigMenu);

        info->StructSize = sizeof(*info);
        info->Flags = PF_NONE;
        info->DiskMenu = {};
        info->PluginMenu = {};
        info->PluginConfig = {};
        info->PluginMenu.Guids = &pandoc_viewer::kPluginMenuGuid;
        info->PluginMenu.Strings = pluginMenu;
        info->PluginMenu.Count = 1;
        info->PluginConfig.Guids = &pandoc_viewer::kConfigMenuGuid;
        info->PluginConfig.Strings = configMenu;
        info->PluginConfig.Count = 1;
        info->CommandPrefix = L"pview";
        info->Instance = nullptr;
    }
    catch (...)
    {
    }
}

extern "C" HANDLE WINAPI OpenW(const OpenInfo* info)
{
    if (!info)
        return nullptr;
    try
    {
        pandoc_viewer::Log(L"OpenW invocation: " + std::to_wstring(info->OpenFrom));
        if (info->OpenFrom == OPEN_COMMANDLINE)
        {
            const auto* command = reinterpret_cast<const OpenCommandLineInfo*>(info->Data);
            std::wstring parseError;
            const auto path = pandoc_viewer::ParseCommandLinePayload(
                command && command->CommandLine ? command->CommandLine : L"", &parseError);
            if (!path)
            {
                pandoc_viewer::ShowError(L"The pview command is invalid.", parseError);
                return nullptr;
            }
            pandoc_viewer::ViewDocument(ResolveCommandPath(*path), pandoc_viewer::InvocationKind::ExplicitCommand);
        }
        else if (info->OpenFrom == OPEN_PLUGINSMENU)
        {
            const auto path = pandoc_viewer::CurrentPanelFile();
            if (path.empty())
                pandoc_viewer::ShowError(L"No current panel file is available.");
            else
                pandoc_viewer::ViewDocument(path, pandoc_viewer::InvocationKind::PanelMenu);
        }
    }
    catch (const std::exception& exception)
    {
        pandoc_viewer::ShowError(L"An unexpected plugin error occurred.", pandoc_viewer::Utf8ToWide(exception.what()));
    }
    catch (...)
    {
        ReportUnexpectedException();
    }
    return nullptr;
}

extern "C" intptr_t WINAPI ConfigureW(const ConfigureInfo*)
{
    try
    {
        return pandoc_viewer::ShowSettingsDialog() ? TRUE : FALSE;
    }
    catch (const std::exception& exception)
    {
        pandoc_viewer::ShowError(L"Unable to configure Pandoc Viewer.", pandoc_viewer::Utf8ToWide(exception.what()));
    }
    catch (...)
    {
        ReportUnexpectedException();
    }
    return FALSE;
}

extern "C" void WINAPI ExitFARW(const ExitInfo*)
{
    try
    {
        pandoc_viewer::Log(L"plugin unloaded");
        pandoc_viewer::RuntimePandoc().Invalidate();
        pandoc_viewer::ClearStartupInfo();
    }
    catch (...)
    {
    }
}
