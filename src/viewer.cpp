#include "viewer.hpp"

#include <chrono>
#include <cstddef>
#include <filesystem>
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
    std::wstring validationError;
    const auto source = ValidateSource(input, validationError);
    if (source.empty())
    {
        ShowError(L"Unable to view the document.", validationError);
        result.message = validationError;
        return result;
    }

    const SettingsRepository repository;
    const auto settings = repository.Load();
    SetDiagnosticLogging(settings.diagnosticLogging);
    Log(L"input file: " + source.wstring());

    const auto pandoc = RuntimePandoc().FindPandoc(settings);
    if (!pandoc.available)
    {
        ShowError(L"Pandoc is unavailable.", pandoc.error);
        result.message = pandoc.error;
        return result;
    }
    Log(L"Pandoc found: " + pandoc.executable.wstring() + L" (" + pandoc.version + L")");

    const auto fileType = FindFileType(source);
    std::wstring reader;
    if (fileType)
    {
        const auto readers = RuntimePandoc().GetReaders(pandoc, settings.timeoutSeconds);
        if (!readers.available)
        {
            ShowError(L"Pandoc input-format detection failed.", readers.error);
            result.message = readers.error;
            return result;
        }
        if (readers.readers.find(fileType->pandocReader) == readers.readers.end())
        {
            result.message = L"This Pandoc installation does not provide the '" + fileType->pandocReader + L"' input reader.";
            ShowError(L"The selected document format is not supported.", result.message);
            return result;
        }
        reader = fileType->pandocReader;
    }
    else if (invocation != InvocationKind::ExplicitCommand)
    {
        result.message = L"The file extension is not in Pandoc Viewer's automatic document mapping: " + source.extension().wstring();
        ShowError(L"The selected document format is not supported automatically.", result.message);
        return result;
    }
    else if (LooksTextIncompatible(source))
    {
        result.message =
            L"The file appears to be binary and its extension (" + source.extension().wstring() +
            L") is not in Pandoc Viewer's document mapping, so Pandoc has no reader to use.\n\n"
            L"Far Manager's own viewer (Ctrl+Shift+F3) shows binary files directly.";
        ShowError(L"This file cannot be converted to text.", result.message);
        return result;
    }

    TemporaryFile output(settings.outputFormat == OutputFormat::Markdown);
    if (!output.valid())
    {
        result.message = L"Unable to create a temporary output file.";
        ShowError(result.message);
        return result;
    }

    std::vector<std::wstring> arguments;
    if (!reader.empty())
        arguments.emplace_back(L"--from=" + reader);
    arguments.emplace_back(settings.outputFormat == OutputFormat::Markdown ? L"--to=markdown" : L"--to=plain");
    arguments.emplace_back(L"--output=" + output.path().wstring());
    arguments.emplace_back(source.wstring());

    Log(L"reader: " + (reader.empty() ? std::wstring(L"Pandoc inference") : reader));
    Log(L"output format: " + std::wstring(settings.outputFormat == OutputFormat::Markdown ? L"markdown" : L"plain"));
    Log(L"temporary output: " + output.path().wstring());

    const auto process = RunProcess(pandoc.executable, arguments, TimeoutMilliseconds(settings), source.parent_path());
    Log(L"process exit code: " + std::to_wstring(process.exitCode) + L", duration ms: " + std::to_wstring(process.durationMs));
    if (!process.started || process.timedOut || process.win32Error != ERROR_SUCCESS || process.exitCode != 0)
    {
        result.message = ProcessFailureDetails(process);
        ShowError(L"Pandoc could not convert the document.", result.message);
        return result;
    }

    const auto outputAttributes = GetFileAttributesW(output.path().c_str());
    if (outputAttributes == INVALID_FILE_ATTRIBUTES || (outputAttributes & FILE_ATTRIBUTE_DIRECTORY))
    {
        result.message = L"Pandoc reported success but did not create a readable output file.";
        ShowError(L"Unable to open the converted document.", result.message);
        return result;
    }

    if (!process.stderrUtf8.empty())
        Log(L"Pandoc warning: " + TruncateDiagnostic(Utf8ToWide(process.stderrUtf8), 1000));

    // VF_DISABLEHISTORY keeps the throw-away %TEMP% path out of Far's viewer history
    // (Alt+F11); the entry would otherwise survive the temporary file it names.
    // The viewer is intentionally modal, so the temporary file outlives the call.
    Log(L"opening Far Viewer");
    const auto viewerResult = FarInfo().Viewer(
        output.path().c_str(), source.c_str(), 0, 0, -1, -1, VF_DISABLEHISTORY, CP_UTF8);
    if (!viewerResult)
    {
        result.message = L"Far Manager's internal Viewer could not open the converted text.";
        ShowError(L"Unable to open the converted document.", result.message);
        return result;
    }

    result.success = true;
    return result;
}
}
