#pragma once

// Optional in-process conversion engine: Weavon's C ABI (crates/weavon-c,
// header include/weavon.h), loaded at run time from weavon_c.dll.
//
// The library is loaded dynamically rather than linked, so building the plugin
// never needs a Rust toolchain and the plugin keeps working with plain
// pandoc.exe when the DLL is absent.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>

#include <windows.h>

namespace pandoc_viewer
{
// Mirror of the parts of weavon.h this plugin uses. Layout and values must stay
// identical to the header shipped with the Weavon release being loaded.
extern "C"
{
    struct WeavonResult
    {
        std::int32_t status;
        std::uint8_t* data;
        std::size_t len;
        char* error;
    };

    using WeavonVersionFn = const char* (*)();
    using WeavonConvertFn = WeavonResult (*)(
        const std::uint8_t* input, std::size_t inputLen, const char* from, const char* to, std::int32_t mode);
    using WeavonResultFreeFn = void (*)(WeavonResult* result);
}

constexpr std::int32_t kWeavonOk = 0;
constexpr std::int32_t kWeavonErrInvalidArg = 1;
constexpr std::int32_t kWeavonErrConvert = 2;
constexpr std::int32_t kWeavonErrPanic = 3;
constexpr std::int32_t kWeavonErrUtf8 = 4;

constexpr std::int32_t kWeavonModeNative = 0;
constexpr std::int32_t kWeavonModeCompatPandoc = 1;

// Weavon rejects input above 64 MiB with WEAVON_ERR_INVALID_ARG. Checking first
// avoids reading such a file into memory only to have it refused.
constexpr unsigned long long kWeavonMaxInputBytes = 64ULL * 1024ULL * 1024ULL;

inline constexpr wchar_t kWeavonLibraryName[] = L"weavon_c.dll";

struct WeavonApi
{
    WeavonVersionFn version = nullptr;
    WeavonConvertFn convert = nullptr;
    WeavonResultFreeFn free = nullptr;

    [[nodiscard]] bool complete() const noexcept { return version && convert && free; }
};

struct WeavonInfo
{
    std::filesystem::path library;
    std::wstring version;
    bool available = false;
    std::wstring error;
    WeavonApi api;
};

struct WeavonConversion
{
    bool succeeded = false;
    bool timedOut = false;
    std::int32_t status = kWeavonOk;
    std::string output;
    std::wstring error;
    unsigned long long durationMs = 0;
};

// Runs one conversion on a dedicated worker thread and waits up to timeoutMs.
//
// An in-process call cannot be killed the way pandoc.exe can. On timeout the
// worker is abandoned: it keeps running, frees its own result when Weavon
// returns, and holds a reference on this module so the plugin DLL cannot be
// unloaded underneath it. An empty `from` lets Weavon pick the reader.
WeavonConversion RunWeavonConversion(
    const WeavonApi& api,
    std::string input,
    std::string from,
    std::string to,
    std::int32_t mode,
    DWORD timeoutMs);

std::wstring DescribeWeavonStatus(std::int32_t status);

class WeavonRuntime
{
public:
    // Looks for weavon_c.dll next to the plugin DLL, then in its bin
    // subdirectory. PATH is deliberately not searched for a DLL that runs
    // in-process inside Far Manager.
    WeavonInfo FindWeavon(bool refresh = false);
    void Invalidate() noexcept;

private:
    std::mutex mutex_;
    bool cached_ = false;
    WeavonInfo cache_;
};

WeavonRuntime& RuntimeWeavon();
}
