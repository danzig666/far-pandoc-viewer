// The Weavon backend: worker-thread conversion, timeout abandonment and
// library discovery. The C ABI is replaced by in-process fakes, so these tests
// need no weavon_c.dll.

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#include <windows.h>

#include "globals.hpp"
#include "weavon.hpp"
#include "test_support.hpp"

namespace
{
using pandoc_viewer::WeavonResult;

std::atomic<int> g_frees{0};
std::atomic<int> g_sleepMs{0};
std::string g_lastFrom;
std::string g_lastTo;
std::int32_t g_lastMode = -1;

char* CopyString(const std::string& value)
{
    auto* copy = new char[value.size() + 1];
    std::memcpy(copy, value.c_str(), value.size() + 1);
    return copy;
}

const char* FakeVersion() { return "0.0-test"; }

WeavonResult FakeConvert(const std::uint8_t* input, const std::size_t length, const char* from, const char* to,
    const std::int32_t mode)
{
    if (const auto sleep = g_sleepMs.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(sleep));
    g_lastFrom = from ? from : "<null>";
    g_lastTo = to ? to : "<null>";
    g_lastMode = mode;

    const std::string text(reinterpret_cast<const char*>(input), length);
    WeavonResult result{};
    if (text == "fail")
    {
        result.status = pandoc_viewer::kWeavonErrConvert;
        result.error = CopyString("unknown reader");
        return result;
    }
    const auto output = "converted:" + text;
    result.status = pandoc_viewer::kWeavonOk;
    result.len = output.size();
    result.data = reinterpret_cast<std::uint8_t*>(CopyString(output));
    return result;
}

void FakeFree(WeavonResult* result)
{
    if (!result)
        return;
    delete[] reinterpret_cast<char*>(result->data);
    delete[] result->error;
    *result = {};
    ++g_frees;
}

void Step(const char* text)
{
    std::cout << "    [weavon] " << text << std::endl;
}

pandoc_viewer::WeavonApi FakeApi()
{
    return {FakeVersion, FakeConvert, FakeFree};
}

void PretendPluginLivesIn(const std::filesystem::path& directory)
{
    static std::wstring moduleName;
    moduleName = (directory / L"PandocViewer.dll").wstring();
    PluginStartupInfo startup{};
    startup.StructSize = sizeof(startup);
    startup.ModuleName = moduleName.c_str();
    pandoc_viewer::SetStartupInfo(startup);
}
}

void RunWeavonTests()
{
    using namespace pandoc_viewer;

    Step("success");
    // Success: output is copied out and Weavon's buffer is released once.
    g_frees = 0;
    auto converted = RunWeavonConversion(FakeApi(), "doc", "docx", "plain", kWeavonModeCompatPandoc, 5000);
    TestAssert(converted.succeeded, "fake Weavon conversion did not succeed");
    TestAssert(converted.output == "converted:doc", "Weavon output was not copied");
    TestAssert(g_lastFrom == "docx" && g_lastTo == "plain", "reader or writer name not passed through");
    TestAssert(g_lastMode == kWeavonModeCompatPandoc, "conversion mode not passed through");
    TestAssert(g_frees == 1, "Weavon result was not freed exactly once");

    Step("null reader");
    // An empty reader is passed as NULL so Weavon infers the format.
    converted = RunWeavonConversion(FakeApi(), "doc", "", "markdown", kWeavonModeNative, 5000);
    TestAssert(converted.succeeded && g_lastFrom == "<null>", "empty reader was not passed as NULL");

    Step("error status");
    // A conversion error carries Weavon's status and message.
    g_frees = 0;
    converted = RunWeavonConversion(FakeApi(), "fail", "docx", "plain", kWeavonModeCompatPandoc, 5000);
    TestAssert(!converted.succeeded && !converted.timedOut, "failing conversion was reported as success");
    TestAssert(converted.status == kWeavonErrConvert, "Weavon error status was lost");
    TestAssert(converted.error.find(L"unknown reader") != std::wstring::npos, "Weavon error message was lost");
    TestAssert(g_frees == 1, "failed Weavon result was not freed");

    Step("timeout abandonment");
    // Timeout: the caller returns promptly, the abandoned worker frees its own
    // result once the fake library finally returns.
    g_frees = 0;
    g_sleepMs = 400;
    const auto started = std::chrono::steady_clock::now();
    converted = RunWeavonConversion(FakeApi(), "slow", "docx", "plain", kWeavonModeCompatPandoc, 30);
    const auto waited = std::chrono::steady_clock::now() - started;
    TestAssert(converted.timedOut && !converted.succeeded, "slow conversion did not time out");
    TestAssert(waited < std::chrono::milliseconds(350), "timeout did not return before the conversion finished");
    TestAssert(g_frees == 0, "abandoned result was freed before Weavon returned");
    for (int i = 0; i != 100 && g_frees == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    TestAssert(g_frees == 1, "abandoned worker did not free its result");
    g_sleepMs = 0;

    Step("incomplete API");
    // An incomplete API table is refused without starting a thread.
    converted = RunWeavonConversion(WeavonApi{}, "doc", "docx", "plain", kWeavonModeCompatPandoc, 5000);
    TestAssert(!converted.succeeded && !converted.error.empty(), "missing Weavon API was not reported");

    Step("discovery: missing DLL");
    // Discovery: absent DLL, then a file that is not a loadable DLL.
    const auto root = std::filesystem::temp_directory_path() /
        (L"pv-weavon-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    TestAssert(!error, "could not create fake plugin directory");
    PretendPluginLivesIn(root);

    auto info = RuntimeWeavon().FindWeavon(true);
    TestAssert(!info.available, "Weavon reported available without weavon_c.dll");
    TestAssert(info.error.find(L"weavon_c.dll") != std::wstring::npos, "missing-DLL error does not name the DLL");

    Step("discovery: invalid DLL");
    std::filesystem::create_directories(root / L"bin", error);
    {
        std::ofstream bogus(root / L"bin" / kWeavonLibraryName, std::ios::binary);
        bogus << "not a PE image";
    }
    info = RuntimeWeavon().FindWeavon(true);
    TestAssert(!info.available, "a non-DLL weavon_c.dll was reported available");
    TestAssert(info.library == root / L"bin" / kWeavonLibraryName, "bin\\weavon_c.dll was not discovered");

    Step("cleanup");
    RuntimeWeavon().Invalidate();
    ClearStartupInfo();
    std::filesystem::remove_all(root, error);
}
