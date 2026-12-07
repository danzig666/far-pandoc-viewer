#include "viewer.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include <windows.h>

#include "filetypes.hpp"
#include "globals.hpp"
#include "logging.hpp"
#include "pandoc.hpp"
#include "path_utils.hpp"
#include "process.hpp"
#include "settings.hpp"
#include "temp_file.hpp"
#include "weavon.hpp"
#include "win32_error.hpp"

namespace pandoc_viewer
{
namespace
{
std::wstring ProcessFailureDetails(const ProcessResult& process)
{
    if (!process.started)
        return FormatWin32Error(process.win32Error);
    if (process.timedOut)
        return L"The conversion exceeded the configured timeout and was terminated.";
    auto diagnostic = TruncateDiagnostic(Utf8ToWide(process.stderrUtf8));
    auto result = L"Pandoc exit code: " + std::to_wstring(process.exitCode);
    if (!diagnostic.empty())
        result += L"\n\n" + diagnostic;
    return result;
}

DWORD TimeoutMilliseconds(const Settings& settings)
{
    return static_cast<DWORD>(ClampTimeoutSeconds(settings.timeoutSeconds) * 1000ULL);
}

std::filesystem::path ValidateSource(const std::filesystem::path& input, std::wstring& error)
{
    if (input.empty())
    {
        error = L"No source document was specified.";
        return {};
    }
    std::error_code ec;
    auto source = std::filesystem::absolute(input, ec);
    if (ec)
        source = input;
    source = source.lexically_normal();

    const auto attributes = GetFileAttributesW(source.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        error = L"The document does not exist or cannot be accessed:\n" + source.wstring() + L"\n\n" + FormatWin32Error(GetLastError());
        return {};
    }
    if (attributes & FILE_ATTRIBUTE_DIRECTORY)
    {
        error = L"The selected item is a directory, not a document:\n" + source.wstring();
        return {};
    }

    const auto handle = CreateFileW(source.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        error = L"The document cannot be opened for reading:\n" + source.wstring() + L"\n\n" + FormatWin32Error(GetLastError());
        return {};
    }
    CloseHandle(handle);
    return source;
}


struct Conversion
{
    bool succeeded = false;
    bool timedOut = false;
    std::wstring summary;
    std::wstring details;
};

const wchar_t* OutputFormatName(const Settings& settings)
{
    return settings.outputFormat == OutputFormat::Markdown ? L"markdown" : L"plain";
}

bool ReadWholeFile(const std::filesystem::path& path, std::string& content, std::wstring& error)
{
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file)
    {
        error = L"The document cannot be opened for reading:\n" + FormatWin32Error(GetLastError());
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size))
    {
        error = L"The document size cannot be determined:\n" + FormatWin32Error(GetLastError());
        return false;
    }
    if (static_cast<unsigned long long>(size.QuadPart) > kWeavonMaxInputBytes)
    {
        error = L"The document is larger than the Weavon library's 64 MiB input limit.";
        return false;
    }
    content.resize(static_cast<size_t>(size.QuadPart));
    size_t offset = 0;
    while (offset < content.size())
    {
        DWORD read = 0;
        const auto chunk = static_cast<DWORD>(std::min<size_t>(content.size() - offset, 1U << 24));
        if (!ReadFile(file.get(), content.data() + offset, chunk, &read, nullptr))
        {
            error = L"The document could not be read:\n" + FormatWin32Error(GetLastError());
            return false;
        }
        if (read == 0)
            break;
        offset += read;
    }
    content.resize(offset);
    return true;
}

bool WriteWholeFile(const std::filesystem::path& path, const std::string& content, std::wstring& error)
{
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr));
    if (!file)
    {
        error = L"The temporary output file could not be created:\n" + FormatWin32Error(GetLastError());
        return false;
    }
    size_t offset = 0;
    while (offset < content.size())
    {
        DWORD written = 0;
        const auto chunk = static_cast<DWORD>(std::min<size_t>(content.size() - offset, 1U << 24));
        if (!WriteFile(file.get(), content.data() + offset, chunk, &written, nullptr) || written == 0)
        {
            error = L"The temporary output file could not be written:\n" + FormatWin32Error(GetLastError());
            return false;
        }
        offset += written;
    }
    return true;
}

Conversion ConvertWithPandoc(
    const PandocInfo& pandoc,
    const Settings& settings,
    const std::filesystem::path& source,
    const std::wstring& reader,
    const std::filesystem::path& output)
{
    Conversion conversion;
    if (!reader.empty())
    {
        const auto readers = RuntimePandoc().GetReaders(pandoc, settings.timeoutSeconds);
        if (!readers.available)
        {
            conversion.summary = L"Pandoc input-format detection failed.";
            conversion.details = readers.error;
            return conversion;
        }
        if (readers.readers.find(reader) == readers.readers.end())
        {
            conversion.summary = L"The selected document format is not supported.";
            conversion.details = L"This Pandoc installation does not provide the '" + reader + L"' input reader.";
            return conversion;
        }
    }

    std::vector<std::wstring> arguments;
    if (!reader.empty())
        arguments.emplace_back(L"--from=" + reader);
    arguments.emplace_back(std::wstring(L"--to=") + OutputFormatName(settings));
    arguments.emplace_back(L"--output=" + output.wstring());
    arguments.emplace_back(source.wstring());

    Log(L"engine: pandoc " + pandoc.executable.wstring() + L" (" + pandoc.version + L")");
    const auto process = RunProcess(pandoc.executable, arguments, TimeoutMilliseconds(settings), source.parent_path());
    Log(L"process exit code: " + std::to_wstring(process.exitCode) + L", duration ms: " + std::to_wstring(process.durationMs));
    if (!process.started || process.timedOut || process.win32Error != ERROR_SUCCESS || process.exitCode != 0)
    {
        conversion.timedOut = process.timedOut;
        conversion.summary = L"Pandoc could not convert the document.";
        conversion.details = ProcessFailureDetails(process);
        return conversion;
    }

    const auto outputAttributes = GetFileAttributesW(output.c_str());
    if (outputAttributes == INVALID_FILE_ATTRIBUTES || (outputAttributes & FILE_ATTRIBUTE_DIRECTORY))
    {
        conversion.summary = L"Unable to open the converted document.";
        conversion.details = L"Pandoc reported success but did not create a readable output file.";
        return conversion;
    }

    if (!process.stderrUtf8.empty())
        Log(L"Pandoc warning: " + TruncateDiagnostic(Utf8ToWide(process.stderrUtf8), 1000));
    conversion.succeeded = true;
    return conversion;
}

Conversion ConvertWithWeavon(
    const WeavonInfo& weavon,
    const Settings& settings,
    const std::filesystem::path& source,
    const std::wstring& reader,
    const std::filesystem::path& output)
{
    Conversion conversion;
    conversion.summary = L"Weavon could not convert the document.";

    // Weavon 0.3.0+ lists its readers; with an older DLL the list is empty and
    // an unsupported reader surfaces as a conversion error instead.
    if (!reader.empty() && !weavon.readers.empty() && weavon.readers.find(reader) == weavon.readers.end())
    {
        conversion.summary = L"The selected document format is not supported.";
        conversion.details = L"This Weavon library does not provide the '" + reader + L"' input reader.";
        return conversion;
    }

    std::string input;
    if (!ReadWholeFile(source, input, conversion.details))
        return conversion;

    // A mapped reader uses Pandoc-compatible mode so the text matches what
    // pandoc.exe would produce. Without one (explicit pview: on an unmapped
    // extension), native mode lets Weavon sniff the input format itself.
    const auto mode = reader.empty() ? kWeavonModeNative : kWeavonModeCompatPandoc;
    Log(L"engine: " + weavon.version + L" " + weavon.library.wstring() +
        (mode == kWeavonModeNative ? L" (native mode)" : L" (Pandoc-compatible mode)"));

    const auto result = RunWeavonConversion(weavon.api, std::move(input), WideToUtf8(reader),
        WideToUtf8(OutputFormatName(settings)), mode, TimeoutMilliseconds(settings));
    Log(L"Weavon status: " + DescribeWeavonStatus(result.status) + L", duration ms: " + std::to_wstring(result.durationMs));
    if (!result.succeeded)
    {
        conversion.timedOut = result.timedOut;
        conversion.details = result.error;
        return conversion;
    }

    if (!WriteWholeFile(output, result.output, conversion.details))
    {
        conversion.summary = L"Unable to store the converted document.";
        return conversion;
    }
    conversion.succeeded = true;
    return conversion;
}

}

std::filesystem::path CurrentPanelDirectory()
{
    const auto& startupInfo = FarInfo();
    const auto size = startupInfo.PanelControl(PANEL_ACTIVE, FCTL_GETPANELDIRECTORY, 0, nullptr);
    if (size <= 0)
        return {};
    std::vector<std::byte> buffer(static_cast<size_t>(size));
    auto* directory = reinterpret_cast<FarPanelDirectory*>(buffer.data());
    directory->StructSize = sizeof(*directory);
    if (!startupInfo.PanelControl(PANEL_ACTIVE, FCTL_GETPANELDIRECTORY, size, directory) || !directory->Name)
        return {};
    return std::filesystem::path(directory->Name);
}

std::filesystem::path CurrentPanelFile()
{
    const auto& startupInfo = FarInfo();
    const auto size = startupInfo.PanelControl(PANEL_ACTIVE, FCTL_GETCURRENTPANELITEM, 0, nullptr);
    if (size <= 0)
        return {};
    std::vector<std::byte> buffer(static_cast<size_t>(size));
    auto* item = reinterpret_cast<PluginPanelItem*>(buffer.data());
    FarGetPluginPanelItem request{sizeof(request), static_cast<size_t>(size), item};
    if (!startupInfo.PanelControl(PANEL_ACTIVE, FCTL_GETCURRENTPANELITEM, 0, &request) || !item->FileName)
        return {};
    std::filesystem::path path(item->FileName);
    if (path.is_absolute())
        return path;
    const auto directory = CurrentPanelDirectory();
    return directory.empty() ? path : directory / path;
}

ViewResult ViewDocument(const std::filesystem::path& input, const InvocationKind invocation)
{
    ViewResult result;
    const auto fail = [&result](const std::wstring& summary, const std::wstring& details) {
        result.message = details.empty() ? summary : details;
        ShowError(summary, details);
        return result;
    };

    std::wstring validationError;
    const auto source = ValidateSource(input, validationError);
    if (source.empty())
        return fail(L"Unable to view the document.", validationError);

    const SettingsRepository repository;
    const auto settings = repository.Load();
    SetDiagnosticLogging(settings.diagnosticLogging);
    Log(L"input file: " + source.wstring());

    const auto fileType = FindFileType(source);
    std::wstring reader;
    if (fileType)
    {
        reader = fileType->pandocReader;
    }
    else if (invocation != InvocationKind::ExplicitCommand)
    {
        return fail(L"The selected document format is not supported automatically.",
            L"The file extension is not in Pandoc Viewer's automatic document mapping: " + source.extension().wstring());
    }
    else if (LooksTextIncompatible(source))
    {
        return fail(L"This file cannot be converted to text.",
            L"The file appears to be binary and its extension (" + source.extension().wstring() +
            L") is not in Pandoc Viewer's document mapping, so there is no reader to use.\n\n"
            L"Far Manager's own viewer (Ctrl+Shift+F3) shows binary files directly.");
    }

    // Engine selection. Auto prefers the in-process Weavon library and keeps
    // pandoc.exe as the fallback, both when the DLL is missing and when Weavon
    // fails on a particular document.
    WeavonInfo weavon;
    if (settings.engine != ConversionEngine::Pandoc)
    {
        weavon = RuntimeWeavon().FindWeavon();
        if (!weavon.available)
        {
            Log(L"Weavon unavailable: " + weavon.error);
            if (settings.engine == ConversionEngine::Weavon)
                return fail(L"The Weavon library is unavailable.", weavon.error);
        }
    }

    TemporaryFile output(settings.outputFormat == OutputFormat::Markdown);
    if (!output.valid())
        return fail(L"Unable to create a temporary output file.", {});

    Log(L"reader: " + (reader.empty() ? std::wstring(L"inferred") : reader));
    Log(std::wstring(L"output format: ") + OutputFormatName(settings));
    Log(L"temporary output: " + output.path().wstring());

    Conversion conversion;
    bool converted = false;
    if (weavon.available)
    {
        conversion = ConvertWithWeavon(weavon, settings, source, reader, output.path());
        converted = conversion.succeeded;
        // A timed-out Weavon call is still running in the background; starting
        // Pandoc as well would only double the wait, so fall back on errors only.
        const bool fallback = !converted && !conversion.timedOut && settings.engine == ConversionEngine::Auto;
        if (fallback)
        {
            Log(L"Weavon failed, falling back to Pandoc: " + conversion.details);
            DeleteFileW(output.path().c_str());
        }
        else if (!converted)
        {
            return fail(conversion.summary, conversion.details);
        }
    }

    if (!converted)
    {
        const auto pandoc = RuntimePandoc().FindPandoc(settings);
        if (!pandoc.available)
        {
            if (weavon.available)
                return fail(conversion.summary, conversion.details +
                    L"\n\nPandoc is not available as a fallback either:\n" + pandoc.error);
            return fail(L"Pandoc is unavailable.", pandoc.error);
        }
        conversion = ConvertWithPandoc(pandoc, settings, source, reader, output.path());
        if (!conversion.succeeded)
            return fail(conversion.summary, conversion.details);
    }

    // VF_DISABLEHISTORY keeps the throw-away %TEMP% path out of Far's viewer history
    // (Alt+F11); the entry would otherwise survive the temporary file it names.
    // The viewer is intentionally modal, so the temporary file outlives the call.
    Log(L"opening Far Viewer");
    const auto viewerResult = FarInfo().Viewer(
        output.path().c_str(), source.c_str(), 0, 0, -1, -1, VF_DISABLEHISTORY, CP_UTF8);
    if (!viewerResult)
        return fail(L"Unable to open the converted document.",
            L"Far Manager's internal Viewer could not open the converted text.");

    result.success = true;
    return result;
}
}
