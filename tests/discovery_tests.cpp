// Section 12: Pandoc discovery precedence.
//
// On a normal developer machine Pandoc is on PATH, so the "next to the plugin"
// rules never actually fire and a regression there would go unnoticed. These
// tests build a fake plugin directory, drop a stand-in pandoc.exe into it, and
// assert that it wins over the real Pandoc on PATH.

#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>

#include <windows.h>

#include "globals.hpp"
#include "pandoc.hpp"
#include "path_utils.hpp"
#include "settings.hpp"
#include "test_support.hpp"

namespace
{
std::filesystem::path CurrentExecutable()
{
    std::wstring buffer(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    TestAssert(length != 0 && length < buffer.size(), "GetModuleFileNameW failed");
    buffer.resize(length);
    return buffer;
}

// The test executable answers --version like Pandoc does, so DiscoverPandoc's
// "run it and parse the first line" step succeeds against the stand-in.
void InstallFakePandoc(const std::filesystem::path& target)
{
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    TestAssert(!error, "could not create fake plugin directory");
    std::filesystem::copy_file(CurrentExecutable(), target,
        std::filesystem::copy_options::overwrite_existing, error);
    TestAssert(!error, "could not install the stand-in pandoc.exe");
}

// PluginDirectory() is the parent of PluginStartupInfo::ModuleName, which Far
// fills with the full path of the plugin DLL.
void PretendPluginLivesIn(const std::filesystem::path& directory)
{
    static std::wstring moduleName;
    moduleName = (directory / L"PandocViewer.dll").wstring();
    PluginStartupInfo startup{};
    startup.StructSize = sizeof(startup);
    startup.ModuleName = moduleName.c_str();
    pandoc_viewer::SetStartupInfo(startup);
}

// Progress with elapsed time, unbuffered, so a CI hang shows the step it is in.
void Step(const char* text)
{
    static const auto start = std::chrono::steady_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();
    std::cout << "    [discovery +" << ms << " ms] " << text << std::endl;
}

bool SamePath(const std::filesystem::path& left, const std::filesystem::path& right)
{
    return pandoc_viewer::ToLower(left.lexically_normal().wstring()) ==
        pandoc_viewer::ToLower(right.lexically_normal().wstring());
}
}

void RunDiscoveryTests()
{
    const auto root = std::filesystem::temp_directory_path() /
        (L"pv-discovery-" + std::to_wstring(GetCurrentProcessId()));
    const auto beside = root / L"pandoc.exe";
    const auto inBin = root / L"bin" / L"pandoc.exe";

    std::error_code error;
    std::filesystem::remove_all(root, error);

    PretendPluginLivesIn(root);
    pandoc_viewer::Settings settings; // no configured path: discovery applies

    Step("1 plugin directory");
    // 1. pandoc.exe next to the plugin DLL beats whatever is on PATH.
    InstallFakePandoc(beside);
    auto found = pandoc_viewer::RuntimePandoc().FindPandoc(settings, true);
    TestAssert(found.available, "stand-in pandoc next to the plugin was not usable");
    TestAssert(SamePath(found.executable, beside),
        "discovery did not prefer pandoc.exe in the plugin directory");

    Step("2 bin subdirectory");
    // 2. With that removed, bin\pandoc.exe below the plugin directory is next.
    std::filesystem::remove(beside, error);
    TestAssert(!error, "could not remove the plugin-directory stand-in");
    InstallFakePandoc(inBin);
    found = pandoc_viewer::RuntimePandoc().FindPandoc(settings, true);
    TestAssert(found.available, "stand-in pandoc in bin was not usable");
    TestAssert(SamePath(found.executable, inBin),
        "discovery did not fall back to bin\\pandoc.exe");

    Step("3 PATH fallback");
    // 3. With neither present, discovery falls through to PATH. Whether a real
    //    Pandoc is installed is not this test's business; only that the search
    //    left the plugin directory behind.
    std::filesystem::remove(inBin, error);
    found = pandoc_viewer::RuntimePandoc().FindPandoc(settings, true);
    Step(found.executable.empty() ? "3 no Pandoc on PATH" : "3 found a Pandoc on PATH");
    TestAssert(!SamePath(found.executable, beside) && !SamePath(found.executable, inBin),
        "discovery returned a plugin-directory path that no longer exists");

    Step("4 configured path");
    // 4. An explicitly configured executable outranks the plugin directory.
    InstallFakePandoc(beside);
    const auto configured = root / L"configured" / L"pandoc.exe";
    InstallFakePandoc(configured);
    settings.configuredPandoc = configured;
    found = pandoc_viewer::RuntimePandoc().FindPandoc(settings, true);
    TestAssert(found.available, "configured stand-in pandoc was not usable");
    TestAssert(SamePath(found.executable, configured),
        "an explicitly configured Pandoc did not take precedence");

    Step("5 relative configured path");
    // 5. A relative configured path is resolved below the plugin directory.
    settings.configuredPandoc = L"pandoc.exe";
    found = pandoc_viewer::RuntimePandoc().FindPandoc(settings, true);
    TestAssert(SamePath(found.executable, beside),
        "a relative configured path was not resolved against the plugin directory");

    Step("cleanup");
    pandoc_viewer::RuntimePandoc().Invalidate();
    pandoc_viewer::ClearStartupInfo();
    std::filesystem::remove_all(root, error);
}
