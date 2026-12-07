#include "weavon.hpp"

#include <chrono>
#include <memory>
#include <utility>
#include <vector>

#include "globals.hpp"
#include "path_utils.hpp"
#include "process.hpp"
#include "win32_error.hpp"

namespace pandoc_viewer
{
namespace
{
// State shared by the waiting caller and the worker thread. Whichever side
// finishes last releases it; `abandoned` decides who frees Weavon's result.
struct WeavonJob
{
    WeavonApi api;
    std::string input;
    std::string from;
    std::string to;
    std::int32_t mode = kWeavonModeCompatPandoc;
    DWORD timeoutMs = 0;

    // Set only with a 0.3.0+ DLL. Owned by the worker, which frees it after
    // weavon_convert_ex returns; the caller may cancel it, under `mutex`,
    // only while `finished` is false, so it is never cancelled after free.
    WeavonCancelToken* token = nullptr;

    UniqueHandle done;
    std::mutex mutex;
    bool finished = false;
    bool abandoned = false;
    bool threw = false;
    WeavonResult result{};
};

struct WorkerStart
{
    std::shared_ptr<WeavonJob> job;
    HMODULE self = nullptr;
};

DWORD WINAPI WeavonWorker(void* parameter)
{
    HMODULE self = nullptr;
    {
        std::unique_ptr<WorkerStart> start(static_cast<WorkerStart*>(parameter));
        self = start->self;
        const auto job = std::move(start->job);
        start.reset();

        WeavonResult result{};
        bool threw = false;
        try
        {
            const auto* data = reinterpret_cast<const std::uint8_t*>(job->input.data());
            const char* from = job->from.empty() ? nullptr : job->from.c_str();
            if (job->token)
            {
                auto options = job->api.optionsDefault();
                options.mode = job->mode;
                options.timeout_ms = job->timeoutMs;
                options.cancel_token = job->token;
                result = job->api.convertEx(data, job->input.size(), from, job->to.c_str(), &options);
            }
            else
            {
                result = job->api.convert(data, job->input.size(), from, job->to.c_str(), job->mode);
            }
        }
        catch (...)
        {
            threw = true;
        }

        bool freeHere = false;
        {
            std::lock_guard lock(job->mutex);
            job->finished = true;
            if (job->abandoned)
            {
                freeHere = true;
            }
            else
            {
                job->result = result;
                job->threw = threw;
            }
        }
        if (freeHere && !threw)
            job->api.free(&result);
        if (job->token)
        {
            job->api.tokenFree(job->token);
            job->token = nullptr;
        }
        SetEvent(job->done.get());
    }
    // Every C++ object of this thread is destroyed above; release the reference
    // that kept this module's code mapped while the worker was running.
    if (self)
        FreeLibraryAndExitThread(self, 0);
    return 0;
}

HMODULE PinThisModule()
{
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&WeavonWorker), &module))
        return nullptr;
    return module;
}

template <typename Function>
Function LoadSymbol(const HMODULE module, const char* name)
{
    return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module, name)));
}

std::string_view ResultError(const WeavonResult& result)
{
    return result.error ? std::string_view(result.error) : std::string_view{};
}

bool IsRegularFile(const std::filesystem::path& path)
{
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

WeavonInfo LoadWeavon()
{
    WeavonInfo info;
    const auto directory = PluginDirectory();
    if (directory.empty())
    {
        info.error = L"The plugin directory is unknown, so weavon_c.dll cannot be located.";
        return info;
    }

    for (const auto& candidate : {directory / kWeavonLibraryName, directory / L"bin" / kWeavonLibraryName})
    {
        if (IsRegularFile(candidate))
        {
            info.library = candidate;
            break;
        }
    }
    if (info.library.empty())
    {
        info.error = L"weavon_c.dll was not found next to the plugin or in its bin subdirectory.";
        return info;
    }

    // Resolve the library's own dependencies from its directory and the system
    // directories only, never from the current directory.
    // A damaged or wrong-architecture DLL would otherwise make the loader raise
    // a modal "Bad Image" hard-error box; report it as an error instead.
    DWORD previousMode = 0;
    const bool modeSet = SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &previousMode) != FALSE;
    const auto module = LoadLibraryExW(info.library.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const auto loadError = GetLastError();
    if (modeSet)
        SetThreadErrorMode(previousMode, nullptr);
    if (!module)
    {
        info.error = L"weavon_c.dll could not be loaded:\n" + info.library.wstring() + L"\n\n" +
            FormatWin32Error(loadError);
        return info;
    }

    info.api.version = LoadSymbol<WeavonVersionFn>(module, "weavon_version");
    info.api.convert = LoadSymbol<WeavonConvertFn>(module, "weavon_convert");
    info.api.free = LoadSymbol<WeavonResultFreeFn>(module, "weavon_result_free");
    if (!info.api.complete())
    {
        FreeLibrary(module);
        info.api = {};
        info.error = L"weavon_c.dll does not export weavon_version, weavon_convert and weavon_result_free:\n" +
            info.library.wstring();
        return info;
    }

    info.api.listInputFormats = LoadSymbol<WeavonListFormatsFn>(module, "weavon_list_input_formats");
    info.api.convertEx = LoadSymbol<WeavonConvertExFn>(module, "weavon_convert_ex");
    info.api.optionsDefault = LoadSymbol<WeavonConvertOptionsDefaultFn>(module, "weavon_convert_options_default");
    info.api.tokenNew = LoadSymbol<WeavonCancelTokenNewFn>(module, "weavon_cancel_token_new");
    info.api.tokenCancel = LoadSymbol<WeavonCancelTokenCancelFn>(module, "weavon_cancel_token_cancel");
    info.api.tokenFree = LoadSymbol<WeavonCancelTokenFreeFn>(module, "weavon_cancel_token_free");

    // The module is intentionally never freed: an abandoned conversion may still
    // be executing inside it after a timeout.
    const auto* version = info.api.version();
    info.version = L"Weavon " + (version ? Utf8ToWide(version) : std::wstring(L"(unknown version)"));
    info.readers = ListWeavonReaders(info.api);
    info.available = true;
    return info;
}
}

PandocReaderSet ListWeavonReaders(const WeavonApi& api)
{
    if (!api.listInputFormats || !api.free)
        return {};
    auto result = api.listInputFormats(kWeavonModeCompatPandoc);
    PandocReaderSet readers;
    if (result.status == kWeavonOk && result.data)
        readers = ParsePandocFormatList(std::string_view(reinterpret_cast<const char*>(result.data), result.len));
    api.free(&result);
    return readers;
}

std::wstring DescribeWeavonStatus(const std::int32_t status)
{
    switch (status)
    {
    case kWeavonOk: return L"OK";
    case kWeavonErrInvalidArg: return L"invalid argument";
    case kWeavonErrConvert: return L"conversion error";
    case kWeavonErrPanic: return L"internal error (panic)";
    case kWeavonErrUtf8: return L"invalid UTF-8";
    case kWeavonErrCancelled: return L"cancelled";
    case kWeavonErrTimeout: return L"timed out";
    default: return L"status " + std::to_wstring(status);
    }
}

WeavonConversion RunWeavonConversion(
    const WeavonApi& api,
    std::string input,
    std::string from,
    std::string to,
    const std::int32_t mode,
    const DWORD timeoutMs)
{
    WeavonConversion conversion;
    if (!api.complete())
    {
        conversion.error = L"The Weavon library is not loaded.";
        return conversion;
    }

    auto job = std::make_shared<WeavonJob>();
    job->api = api;
    job->input = std::move(input);
    job->from = std::move(from);
    job->to = std::move(to);
    job->mode = mode;
    job->timeoutMs = timeoutMs;
    job->done.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!job->done)
    {
        conversion.error = L"Unable to create a synchronization event:\n" + FormatWin32Error(GetLastError());
        return conversion;
    }

    const auto self = PinThisModule();
    if (!self)
    {
        conversion.error = L"Unable to pin the plugin module:\n" + FormatWin32Error(GetLastError());
        return conversion;
    }

    // With Weavon 0.3.0+, Weavon enforces the timeout itself and can be told
    // to stop. Its checks are cooperative, so the plugin still waits only a
    // bounded grace period past the timeout before abandoning the worker.
    if (api.cancellable())
        job->token = api.tokenNew();
    const auto waitMs = job->token
        ? (timeoutMs > INFINITE - 1 - kWeavonTimeoutGraceMs ? INFINITE - 1 : timeoutMs + kWeavonTimeoutGraceMs)
        : timeoutMs;

    const auto started = std::chrono::steady_clock::now();
    auto start = std::make_unique<WorkerStart>(WorkerStart{job, self});
    UniqueHandle thread(CreateThread(nullptr, 0, WeavonWorker, start.get(), 0, nullptr));
    if (!thread)
    {
        const auto error = GetLastError();
        if (job->token)
            api.tokenFree(std::exchange(job->token, nullptr));
        FreeLibrary(self);
        conversion.error = L"Unable to start the Weavon worker thread:\n" + FormatWin32Error(error);
        return conversion;
    }
    start.release();

    WaitForSingleObject(job->done.get(), waitMs);
    conversion.durationMs = static_cast<unsigned long long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());

    WeavonResult result{};
    {
        std::lock_guard lock(job->mutex);
        if (!job->finished)
        {
            job->abandoned = true;
            conversion.timedOut = true;
            if (job->token)
            {
                // Still unfinished, so the worker has not freed the token yet.
                api.tokenCancel(job->token);
                conversion.status = kWeavonErrTimeout;
                conversion.error = L"The conversion exceeded the configured timeout and Weavon did not stop in time. "
                    L"It has been cancelled and stops at its next checkpoint, in the background.";
            }
            else
            {
                conversion.error = L"The conversion exceeded the configured timeout. Weavon runs inside Far Manager, "
                    L"so it keeps working in the background until it finishes on its own.";
            }
            return conversion;
        }
        if (job->threw)
        {
            conversion.error = L"The Weavon library raised an unexpected exception.";
            return conversion;
        }
        result = std::exchange(job->result, WeavonResult{});
    }

    conversion.status = result.status;
    if (result.status == kWeavonOk && result.data)
    {
        conversion.output.assign(reinterpret_cast<const char*>(result.data), result.len);
        conversion.succeeded = true;
    }
    else if (result.status == kWeavonErrTimeout)
    {
        conversion.timedOut = true;
        conversion.error = L"The conversion exceeded the configured timeout and was stopped by Weavon.";
    }
    else
    {
        conversion.error = L"Weavon: " + DescribeWeavonStatus(result.status);
        const auto message = ResultError(result);
        if (!message.empty())
            conversion.error += L"\n\n" + TruncateDiagnostic(Utf8ToWide(message));
    }
    api.free(&result);
    return conversion;
}

WeavonInfo WeavonRuntime::FindWeavon(const bool refresh)
{
    std::lock_guard lock(mutex_);
    // A successful load is permanent; a failure is retried on refresh so that a
    // DLL copied in while Far is running is picked up by the Test button.
    if (cached_ && (cache_.available || !refresh))
        return cache_;
    cache_ = LoadWeavon();
    cached_ = true;
    return cache_;
}

void WeavonRuntime::Invalidate() noexcept
{
    std::lock_guard lock(mutex_);
    if (!cache_.available)
    {
        cached_ = false;
        cache_ = {};
    }
}

WeavonRuntime& RuntimeWeavon()
{
    static WeavonRuntime runtime;
    return runtime;
}
}
