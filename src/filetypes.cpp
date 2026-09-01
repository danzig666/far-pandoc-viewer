#include "filetypes.hpp"

#include <algorithm>
#include <sstream>

#include <windows.h>

#include "path_utils.hpp"

namespace pandoc_viewer
{
const std::vector<FileType>& KnownFileTypes()
{
    static const std::vector<FileType> types{
        {L".docx", L"docx"},
        {L".odt", L"odt"},
        {L".epub", L"epub"},
        {L".rtf", L"rtf"},
        {L".pptx", L"pptx"},
        {L".ipynb", L"ipynb"},
        {L".html", L"html"},
        {L".htm", L"html"},
        {L".md", L"markdown"},
        {L".markdown", L"markdown"},
        {L".rst", L"rst"},
        {L".tex", L"latex"},
        {L".latex", L"latex"},
        {L".org", L"org"},
    };
    return types;
}

std::optional<FileType> FindFileType(const std::filesystem::path& path)
{
    const auto extension = ToLower(path.extension().wstring());
    for (const auto& type : KnownFileTypes())
    {
        if (type.extension == extension)
            return type;
    }
    return std::nullopt;
}

PandocReaderSet ParsePandocFormatList(const std::string_view outputUtf8)
{
    PandocReaderSet result;
    std::istringstream stream{std::string(outputUtf8)};
    std::string line;
    while (std::getline(stream, line))
    {
        line = Trim(line);
        if (line.empty())
            continue;
        auto wide = ToLower(Utf8ToWide(line));
        if (!wide.empty())
            result.emplace(std::move(wide));
    }
    return result;
}

bool IsSupportedFile(const std::filesystem::path& path, const PandocReaderSet& readers)
{
    const auto type = FindFileType(path);
    return type && readers.find(type->pandocReader) != readers.end();
}

// Section 20 asks for an explicit pview: to fall through to Pandoc's own
// extension inference. Pandoc does not reject binary input on that path: it warns
// that it could not deduce the format, falls back to markdown and exits 0, which
// would present binary garbage as a successful conversion and, for a large
// executable, burn the whole timeout doing it. A NUL byte in the first block is
// the cheap, reliable signal that this is not text.
bool LooksTextIncompatible(const std::filesystem::path& path)
{
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;

    char buffer[8192];
    DWORD read = 0;
    const auto readOk = ReadFile(handle, buffer, sizeof(buffer), &read, nullptr) != FALSE;
    CloseHandle(handle);
    if (!readOk)
        return false;
    return std::find(buffer, buffer + read, '\0') != buffer + read;
}
}
