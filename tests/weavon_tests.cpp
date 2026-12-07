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

}

// --- Weavon 0.3.0 surface: cancel tokens, weavon_convert_ex, format list ---
// The real token is opaque; the fake gives it a body.
struct pandoc_viewer::WeavonCancelToken
{
    std::atomic<bool> cancelled{false};
};

namespace
{
std::atomic<int> g_tokensNew{0};
std::atomic<int> g_tokensFreed{0};
std::atomic<bool> g_ignoreTimeout{false};
std::uint64_t g_lastTimeoutMs = 0;

pandoc_viewer::WeavonCancelToken* FakeTokenNew()
{
    ++g_tokensNew;
    return new pandoc_viewer::WeavonCancelToken;
}

void FakeTokenCancel(pandoc_viewer::WeavonCancelToken* token)
{
    if (token)
        token->cancelled = true;
}

void FakeTokenFree(pandoc_viewer::WeavonCancelToken* token)
{
    if (!token)
        return;
    delete token;
    ++g_tokensFreed;
}

pandoc_viewer::WeavonConvertOptions FakeOptionsDefault()
{
    pandoc_viewer::WeavonConvertOptions options{};
    options.struct_size = sizeof(options);
    return options;
}

// Sleeps g_sleepMs in small steps, polling the token and (unless told to
// ignore it) the deadline, like Weavon's cooperative checkpoints.
WeavonResult FakeConvertEx(const std::uint8_t* input, const std::size_t length, const char* from, const char* to,
    const pandoc_viewer::WeavonConvertOptions* options)
{
    g_lastTimeoutMs = options->timeout_ms;
    const auto started = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - started < std::chrono::milliseconds(g_sleepMs.load()))
    {
        if (options->cancel_token && options->cancel_token->cancelled)
        {
            WeavonResult result{};
            result.status = pandoc_viewer::kWeavonErrCancelled;
            result.error = CopyString("cancelled");
            return result;
        }
        if (!g_ignoreTimeout && options->timeout_ms &&
            std::chrono::steady_clock::now() - started > std::chrono::milliseconds(options->timeout_ms))
        {
            WeavonResult result{};
            result.status = pandoc_viewer::kWeavonErrTimeout;
            result.error = CopyString("timed out");
            return result;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const auto sleep = g_sleepMs.exchange(0);
    auto result = FakeConvert(input, length, from, to, options->mode);
    g_sleepMs = sleep;
    return result;
}

WeavonResult FakeListInputFormats(const std::int32_t)
{
    const std::string list = "docx\nhtml\nmarkdown\npptx\n";
    WeavonResult result{};
    result.status = pandoc_viewer::kWeavonOk;
    result.len = list.size();
    result.data = reinterpret_cast<std::uint8_t*>(CopyString(list));
    return result;
}

pandoc_viewer::WeavonApi FakeApi03()
{
    pandoc_viewer::WeavonApi api{FakeVersion, FakeConvert, FakeFree};
    api.listInputFormats = FakeListInputFormats;
    api.convertEx = FakeConvertEx;
    api.optionsDefault = FakeOptionsDefault;
    api.tokenNew = FakeTokenNew;
    api.tokenCancel = FakeTokenCancel;
    api.tokenFree = FakeTokenFree;
    return api;
}

template <typename Condition>
bool WaitFor(Condition condition, const int milliseconds = 5000)
{
    for (int waited = 0; waited < milliseconds && !condition(); waited += 10)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return condition();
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
    // --- Weavon 0.3.0: weavon_convert_ex with timeout_ms and a cancel token ---
    Step("0.3.0: format list");
    const auto readers = ListWeavonReaders(FakeApi03());
    TestAssert(readers.size() == 4 && readers.count(L"docx") && readers.count(L"pptx"),
        "weavon_list_input_formats output was not parsed");
    TestAssert(ListWeavonReaders(FakeApi()).empty(), "a 0.2.0 API produced a reader list");

    Step("0.3.0: convert_ex success");
    g_frees = 0;
    g_tokensNew = 0;
    g_tokensFreed = 0;
    converted = RunWeavonConversion(FakeApi03(), "doc", "docx", "plain", kWeavonModeCompatPandoc, 5000);
    TestAssert(converted.succeeded && converted.output == "converted:doc", "convert_ex conversion failed");
    TestAssert(g_lastTimeoutMs == 5000, "timeout_ms was not passed to weavon_convert_ex");
    TestAssert(g_lastMode == kWeavonModeCompatPandoc, "mode was not passed in WeavonConvertOptions");
    TestAssert(g_frees == 1, "convert_ex result was not freed exactly once");
    TestAssert(WaitFor([] { return g_tokensFreed == 1; }) && g_tokensNew == 1, "cancel token was not freed");

    Step("0.3.0: Weavon-side timeout");
    g_frees = 0;
    g_tokensFreed = 0;
    g_sleepMs = 5000;
    const auto exStarted = std::chrono::steady_clock::now();
    converted = RunWeavonConversion(FakeApi03(), "slow", "docx", "plain", kWeavonModeCompatPandoc, 50);
    const auto exWaited = std::chrono::steady_clock::now() - exStarted;
    TestAssert(converted.timedOut && !converted.succeeded, "Weavon-side timeout was not reported as a timeout");
    TestAssert(converted.status == kWeavonErrTimeout, "WEAVON_ERR_TIMEOUT status was lost");
    TestAssert(exWaited < std::chrono::milliseconds(2000), "Weavon-side timeout waited for the grace period");
    TestAssert(g_frees == 1, "timed-out result was not freed by the caller");
    TestAssert(WaitFor([] { return g_tokensFreed == 1; }), "token not freed after Weavon-side timeout");

    Step("0.3.0: late Weavon is cancelled after the grace period");
    g_frees = 0;
    g_tokensFreed = 0;
    g_ignoreTimeout = true;
    const auto lateStarted = std::chrono::steady_clock::now();
    converted = RunWeavonConversion(FakeApi03(), "slow", "docx", "plain", kWeavonModeCompatPandoc, 30);
    const auto lateWaited = std::chrono::steady_clock::now() - lateStarted;
    TestAssert(converted.timedOut && !converted.succeeded, "late Weavon was not reported as timed out");
    TestAssert(lateWaited >= std::chrono::milliseconds(kWeavonTimeoutGraceMs) &&
        lateWaited < std::chrono::milliseconds(kWeavonTimeoutGraceMs + 2000), "grace period not applied");
    TestAssert(WaitFor([] { return g_frees == 1 && g_tokensFreed == 1; }),
        "cancelled worker did not stop and free its result and token");
    g_ignoreTimeout = false;
    g_sleepMs = 0;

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
