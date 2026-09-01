// Stress and concurrency harness for specification sections 63-65.
//
// Far Manager cannot be driven from a redirected/non-interactive console, so the
// leak-sensitive part of the plugin is exercised here directly: the production
// Pandoc discovery, file-type mapping, temporary-directory RAII and CreateProcessW
// runner are linked in unmodified. Only the Far Viewer call and the error dialogs,
// which own no handles and no temporary files, are absent.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>
#include <psapi.h>

#include "filetypes.hpp"
#include "pandoc.hpp"
#include "path_utils.hpp"
#include "process.hpp"
#include "settings.hpp"
#include "temp_file.hpp"

namespace
{
using namespace pandoc_viewer;

struct Options
{
    std::filesystem::path documents;
    std::filesystem::path record;
    unsigned iterations = 200;
    unsigned threads = 1;
    std::wstring label = L"stress";
};

struct Failure
{
    std::wstring document;
    std::wstring reason;
};

std::mutex g_reportMutex;
std::vector<Failure> g_failures;
std::set<std::wstring> g_temporaryPaths;
std::atomic<unsigned> g_completed{0};

void RecordFailure(const std::filesystem::path& document, std::wstring reason)
{
    std::lock_guard lock(g_reportMutex);
    g_failures.push_back({document.filename().wstring(), std::move(reason)});
}

// Every conversion must land in its own directory; a repeat would mean two views
// could overwrite each other's output (section 63) or collide across Far
// instances (section 64). The directory, not the fixed document.txt inside it,
// is what carries the uniqueness.
bool RecordTemporaryPath(const std::filesystem::path& file)
{
    std::lock_guard lock(g_reportMutex);
    return g_temporaryPaths.insert(ToLower(file.parent_path().wstring())).second;
}

// Only this process's own directories may be counted: a second stress process
// (or a real second Far) has in-flight directories in the same shared root.
size_t SurvivingOwnDirectories()
{
    std::lock_guard lock(g_reportMutex);
    size_t count = 0;
    std::error_code error;
    for (const auto& directory : g_temporaryPaths)
    {
        if (std::filesystem::exists(directory, error))
            ++count;
    }
    return count;
}

std::filesystem::path TemporaryRoot()
{
    std::wstring buffer(32768, L'\0');
    const auto length = GetTempPathW(static_cast<DWORD>(buffer.size()), buffer.data());
    if (!length || length >= buffer.size())
        return {};
    buffer.resize(length);
    return std::filesystem::path(buffer) / L"FarPandocViewer";
}

// Counts only the per-conversion directories, never the log file that the plugin
// deliberately keeps in the same root.
size_t TemporaryResidue()
{
    const auto root = TemporaryRoot();
    std::error_code error;
    if (!std::filesystem::exists(root, error))
        return 0;
    size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(root, error))
    {
        if (entry.is_directory(error))
            ++count;
    }
    return count;
}

DWORD CurrentHandleCount()
{
    DWORD handles = 0;
    return GetProcessHandleCount(GetCurrentProcess(), &handles) ? handles : 0;
}

size_t CurrentPrivateBytes()
{
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)))
        return 0;
    return counters.PrivateUsage;
}

std::vector<std::filesystem::path> CollectDocuments(const std::filesystem::path& directory)
{
    std::vector<std::filesystem::path> documents;
    std::error_code error;
    // viewer.cpp always hands Pandoc an absolute source, because the child's
    // working directory is the document's own folder. Match that here.
    const auto root = std::filesystem::absolute(directory, error).lexically_normal();
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root, error))
    {
        if (!entry.is_regular_file(error))
            continue;
        const auto path = entry.path();
        if (!FindFileType(path))
            continue;
        // samples/invalid holds fixtures that are meant to fail conversion.
        if (path.parent_path().filename() == L"invalid")
            continue;
        documents.push_back(path);
    }
    std::sort(documents.begin(), documents.end());
    return documents;
}

// Mirrors the argument vector that viewer.cpp builds for a plain-text view.
bool ConvertOnce(
    const PandocInfo& pandoc,
    const PandocReaderSet& readers,
    const std::filesystem::path& source,
    const DWORD timeoutMs)
{
    const auto fileType = FindFileType(source);
    if (!fileType || readers.find(fileType->pandocReader) == readers.end())
        return true; // Not convertible with this Pandoc build; skipped, not failed.

    TemporaryFile output(false);
    if (!output.valid())
    {
        RecordFailure(source, L"temporary file could not be created");
        return false;
    }
    if (!RecordTemporaryPath(output.path()))
    {
        RecordFailure(source, L"temporary path collision: " + output.path().wstring());
        return false;
    }

    const std::vector<std::wstring> arguments{
        L"--from=" + fileType->pandocReader,
        L"--to=plain",
        L"--output=" + output.path().wstring(),
        source.wstring(),
    };

    const auto process = RunProcess(pandoc.executable, arguments, timeoutMs, source.parent_path());
    if (!process.started)
    {
        RecordFailure(source, L"pandoc did not start");
        return false;
    }
    if (process.timedOut)
    {
        RecordFailure(source, L"pandoc timed out");
        return false;
    }
    if (process.exitCode != 0)
    {
        RecordFailure(source, L"pandoc exit code " + std::to_wstring(process.exitCode) + L": " +
            TruncateDiagnostic(Utf8ToWide(process.stderrUtf8), 300));
        return false;
    }

    std::error_code error;
    const auto size = std::filesystem::file_size(output.path(), error);
    if (error || size == 0)
    {
        RecordFailure(source, L"conversion produced no output");
        return false;
    }

    g_completed.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool ParseOptions(const int argc, wchar_t** argv, Options& options)
{
    for (int index = 1; index < argc; ++index)
    {
        const std::wstring argument = argv[index];
        const auto value = [&]() -> std::wstring {
            return index + 1 < argc ? argv[++index] : std::wstring{};
        };
        if (argument == L"--documents")
            options.documents = value();
        else if (argument == L"--record")
            options.record = value();
        else if (argument == L"--iterations")
            options.iterations = static_cast<unsigned>(std::max(1, _wtoi(value().c_str())));
        else if (argument == L"--threads")
            options.threads = static_cast<unsigned>(std::max(1, _wtoi(value().c_str())));
        else if (argument == L"--label")
            options.label = value();
        else
        {
            std::wcerr << L"Unknown argument: " << argument << L'\n';
            return false;
        }
    }
    if (options.documents.empty())
    {
        std::wcerr << L"Usage: PandocViewerStress --documents <dir> [--iterations N] "
                      L"[--threads T] [--label name] [--record <file>]\n";
        return false;
    }
    return true;
}
}

int wmain(const int argc, wchar_t** argv)
{
    Options options;
    if (!ParseOptions(argc, argv, options))
        return 2;

    const auto documents = CollectDocuments(options.documents);
    if (documents.empty())
    {
        std::wcerr << L"No mapped documents found under " << options.documents.wstring() << L'\n';
        return 2;
    }

    Settings settings;
    const auto pandoc = RuntimePandoc().FindPandoc(settings);
    if (!pandoc.available)
    {
        std::wcerr << L"Pandoc unavailable: " << pandoc.error << L'\n';
        return 2;
    }
    const auto readers = RuntimePandoc().GetReaders(pandoc, settings.timeoutSeconds);
    if (!readers.available)
    {
        std::wcerr << L"Reader detection failed: " << readers.error << L'\n';
        return 2;
    }

    const auto timeoutMs = static_cast<DWORD>(ClampTimeoutSeconds(settings.timeoutSeconds) * 1000ULL);
    const auto residueBefore = TemporaryResidue();

    // Warm up so that one-off CRT, locale and pipe allocations are not mistaken
    // for a leak by the before/after comparison.
    ConvertOnce(pandoc, readers.readers, documents.front(), timeoutMs);

    const auto handlesBefore = CurrentHandleCount();
    const auto memoryBefore = CurrentPrivateBytes();
    const auto started = std::chrono::steady_clock::now();

    std::atomic<bool> ok{true};
    std::vector<std::thread> workers;
    workers.reserve(options.threads);
    for (unsigned thread = 0; thread != options.threads; ++thread)
    {
        workers.emplace_back([&, thread] {
            for (unsigned iteration = thread; iteration < options.iterations; iteration += options.threads)
            {
                const auto& document = documents[iteration % documents.size()];
                if (!ConvertOnce(pandoc, readers.readers, document, timeoutMs))
                    ok.store(false, std::memory_order_relaxed);
            }
        });
    }
    for (auto& worker : workers)
        worker.join();

    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    const auto handlesAfter = CurrentHandleCount();
    const auto memoryAfter = CurrentPrivateBytes();
    const auto residueAfter = TemporaryResidue();
    const auto ownResidue = SurvivingOwnDirectories();

    std::wcout << L"label:              " << options.label << L'\n'
               << L"pandoc:             " << pandoc.executable.wstring() << L" (" << pandoc.version << L")\n"
               << L"documents:          " << documents.size() << L'\n'
               << L"iterations:         " << options.iterations << L" over " << options.threads << L" thread(s)\n"
               << L"conversions:        " << g_completed.load() << L'\n'
               << L"unique temp paths:  " << g_temporaryPaths.size() << L'\n'
               << L"elapsed ms:         " << elapsed.count() << L'\n'
               << L"handles:            " << handlesBefore << L" -> " << handlesAfter << L'\n'
               << L"private bytes:      " << memoryBefore << L" -> " << memoryAfter << L'\n'
               << L"temp root (shared): " << residueBefore << L" -> " << residueAfter << L'\n'
               << L"own dirs surviving: " << ownResidue << L'\n';

    // A handle leak in the runner would be one or more handles per conversion; a
    // small constant drift from thread pools and the CRT is expected.
    const DWORD handleAllowance = 32;
    if (handlesAfter > handlesBefore + handleAllowance)
    {
        std::wcerr << L"FAIL: process handle count grew by "
                   << (handlesAfter - handlesBefore) << L'\n';
        ok.store(false, std::memory_order_relaxed);
    }
    if (ownResidue != 0)
    {
        std::wcerr << L"FAIL: " << ownResidue
                   << L" temporary directories created by this run were left behind\n";
        ok.store(false, std::memory_order_relaxed);
    }

    // Two concurrent runs write their temporary paths out so that an external
    // comparison can prove two Far instances never share a directory (section 64).
    if (!options.record.empty())
    {
        if (std::FILE* file{}; _wfopen_s(&file, options.record.c_str(), L"w, ccs=UTF-8") == 0 && file)
        {
            for (const auto& path : g_temporaryPaths)
                std::fputws((path + L"\n").c_str(), file);
            std::fclose(file);
        }
        else
        {
            std::wcerr << L"FAIL: could not write " << options.record.wstring() << L'\n';
            ok.store(false, std::memory_order_relaxed);
        }
    }

    for (const auto& failure : g_failures)
        std::wcerr << L"FAIL: " << failure.document << L": " << failure.reason << L'\n';

    if (!ok.load() || !g_failures.empty())
        return 1;

    std::wcout << L"Stress run passed.\n";
    return 0;
}
