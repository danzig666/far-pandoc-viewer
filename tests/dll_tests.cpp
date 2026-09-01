#include <cstring>
#include <iostream>
#include <string_view>

#include <windows.h>

#include <plugin.hpp>

namespace
{
template<typename Function>
Function GetExport(const HMODULE module, const char* name)
{
    const auto address = GetProcAddress(module, name);
    if (!address)
        throw std::runtime_error(std::string("Missing export: ") + name);
    return reinterpret_cast<Function>(address);
}
}

int wmain(const int argc, wchar_t** argv)
{
    if (argc != 2)
    {
        std::cerr << "Expected a plugin DLL path.\n";
        return 2;
    }

    const auto module = LoadLibraryW(argv[1]);
    if (!module)
    {
        std::cerr << "LoadLibraryW failed: " << GetLastError() << '\n';
        return 1;
    }

    try
    {
        using GetGlobalInfoFunction = void (WINAPI*)(GlobalInfo*);
        using GetPluginInfoFunction = void (WINAPI*)(PluginInfo*);
        const auto getGlobalInfo = GetExport<GetGlobalInfoFunction>(module, "GetGlobalInfoW");
        const auto getPluginInfo = GetExport<GetPluginInfoFunction>(module, "GetPluginInfoW");
        GetExport<FARAPIVIEWER>(module, "OpenW");
        GetExport<void*>(module, "SetStartupInfoW");
        GetExport<void*>(module, "ConfigureW");
        GetExport<void*>(module, "ExitFARW");

        GlobalInfo global{};
        getGlobalInfo(&global);
        if (global.StructSize != sizeof(global) || !global.Title || std::wstring_view(global.Title) != L"Pandoc Viewer")
            throw std::runtime_error("GetGlobalInfoW returned invalid data");
        if (global.MinFarVersion.Major != 3 || global.Version.Major != 0 || global.Version.Minor != 1)
            throw std::runtime_error("GetGlobalInfoW returned unexpected versions");

        PluginInfo plugin{};
        getPluginInfo(&plugin);
        if (plugin.StructSize != sizeof(plugin) || !plugin.CommandPrefix || std::wstring_view(plugin.CommandPrefix) != L"pview")
            throw std::runtime_error("GetPluginInfoW returned invalid data");
        if (plugin.PluginMenu.Count != 1 || plugin.PluginConfig.Count != 1 || plugin.Flags != PF_NONE)
            throw std::runtime_error("GetPluginInfoW returned unexpected menu or flags data");

        FreeLibrary(module);
        std::cout << "Plugin binary load and metadata tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        FreeLibrary(module);
        return 1;
    }
}
