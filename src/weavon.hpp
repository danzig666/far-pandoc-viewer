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

#include "filetypes.hpp"

namespace pandoc_viewer
{
// Mirror of the parts of weavon.h this plugin uses. Layout and values must stay
// identical to the header shipped with the Weavon release being loaded.
//
// weavon_version, weavon_convert and weavon_result_free exist since Weavon
// 0.2.0 and are required. The format lists, cancel tokens and
// weavon_convert_ex arrived in 0.3.0 and are used when the DLL exports them.
extern "C"
{
    struct WeavonCancelToken;

    struct WeavonConvertOptions
    {
        std::size_t struct_size;
        std::int32_t mode;
        std::int32_t main_content;
        std::int32_t clean;
        const char* base_url;
        std::uint64_t timeout_ms;
        const WeavonCancelToken* cancel_token;
        std::uint8_t standalone;
        std::uint8_t table_of_contents;
        std::uint8_t reserved[6];
        const char* math_method;
    };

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

    using WeavonListFormatsFn = WeavonResult (*)(std::int32_t mode);
    using WeavonCancelTokenNewFn = WeavonCancelToken* (*)();
    using WeavonCancelTokenCancelFn = void (*)(WeavonCancelToken* token);
    using WeavonCancelTokenFreeFn = void (*)(WeavonCancelToken* token);
    using WeavonConvertOptionsDefaultFn = WeavonConvertOptions (*)();
    using WeavonConvertExFn = WeavonResult (*)(const std::uint8_t* input, std::size_t inputLen,
        const char* from, const char* to, const WeavonConvertOptions* options);
}

// weavon.h 0.3.0, x64: 8 + 3*4 (+4 padding) + 8 + 8 + 8 + 1 + 1 + 6 + 8.
static_assert(sizeof(WeavonConvertOptions) == 64, "WeavonConvertOptions layout differs from weavon.h");
static_assert(offsetof(WeavonConvertOptions, timeout_ms) == 32, "WeavonConvertOptions layout differs from weavon.h");
static_assert(offsetof(WeavonConvertOptions, cancel_token) == 40, "WeavonConvertOptions layout differs from weavon.h");
static_assert(offsetof(WeavonConvertOptions, math_method) == 56, "WeavonConvertOptions layout differs from weavon.h");

constexpr std::int32_t kWeavonOk = 0;
constexpr std::int32_t kWeavonErrInvalidArg = 1;
constexpr std::int32_t kWeavonErrConvert = 2;
constexpr std::int32_t kWeavonErrPanic = 3;
constexpr std::int32_t kWeavonErrUtf8 = 4;
constexpr std::int32_t kWeavonErrCancelled = 5;
constexpr std::int32_t kWeavonErrTimeout = 6;

constexpr std::int32_t kWeavonModeNative = 0;
// WEAVON_MODE_COMPAT_PANDOC_3_14 (alias WEAVON_MODE_COMPAT_PANDOC_3_13).
constexpr std::int32_t kWeavonModeCompatPandoc = 1;

// After weavon_convert_ex's own timeout_ms has passed, how long the plugin
// keeps waiting for Weavon to notice it before giving up on the worker.
// Weavon's timeout is cooperative: a stage without checkpoints runs to its end.
constexpr unsigned long kWeavonTimeoutGraceMs = 3000;

// Weavon rejects input above 64 MiB with WEAVON_ERR_INVALID_ARG. Checking first
// avoids reading such a file into memory only to have it refused.
constexpr unsigned long long kWeavonMaxInputBytes = 64ULL * 1024ULL * 1024ULL;

inline constexpr wchar_t kWeavonLibraryName[] = L"weavon_c.dll";

struct WeavonApi
{
    WeavonVersionFn version = nullptr;
    WeavonConvertFn convert = nullptr;
    WeavonResultFreeFn free = nullptr;

    // Weavon 0.3.0 and later; any of these may be null with an older DLL.
    WeavonListFormatsFn listInputFormats = nullptr;
    WeavonConvertExFn convertEx = nullptr;
    WeavonConvertOptionsDefaultFn optionsDefault = nullptr;
    WeavonCancelTokenNewFn tokenNew = nullptr;
    WeavonCancelTokenCancelFn tokenCancel = nullptr;
    WeavonCancelTokenFreeFn tokenFree = nullptr;

    [[nodiscard]] bool complete() const noexcept { return version && convert && free; }
    [[nodiscard]] bool cancellable() const noexcept
    {
        return convertEx && optionsDefault && tokenNew && tokenCancel && tokenFree;
    }
};

struct WeavonInfo
{
    std::filesystem::path library;
    std::wstring version;
    bool available = false;
    std::wstring error;
    WeavonApi api;
    // Input readers in Pandoc-compatible mode, from weavon_list_input_formats.
    // Empty with a DLL older than 0.3.0: then the reader is not pre-checked.
    PandocReaderSet readers;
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
// An in-process call cannot be killed the way pandoc.exe can. With Weavon
// 0.3.0+ (weavon_convert_ex), Weavon gets the timeout and a cancel token and
// normally stops itself, returning WEAVON_ERR_TIMEOUT. Its checks are
// cooperative, so the caller waits at most kWeavonTimeoutGraceMs longer; then,
// and always with an older DLL, the worker is abandoned (and cancelled where
// possible): it frees its own result when Weavon returns, and holds a
// reference on this module so the plugin DLL cannot be unloaded underneath it.
// An empty `from` lets Weavon pick the reader.
WeavonConversion RunWeavonConversion(
    const WeavonApi& api,
    std::string input,
    std::string from,
    std::string to,
    std::int32_t mode,
    DWORD timeoutMs);

std::wstring DescribeWeavonStatus(std::int32_t status);

// Input readers of Pandoc-compatible mode, or an empty set when the DLL has no
// weavon_list_input_formats (Weavon before 0.3.0) or the call fails.
PandocReaderSet ListWeavonReaders(const WeavonApi& api);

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
