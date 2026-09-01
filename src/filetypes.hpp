#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace pandoc_viewer
{
struct FileType
{
    std::wstring extension;
    std::wstring pandocReader;
};

using PandocReaderSet = std::unordered_set<std::wstring>;

const std::vector<FileType>& KnownFileTypes();
std::optional<FileType> FindFileType(const std::filesystem::path& path);
PandocReaderSet ParsePandocFormatList(std::string_view outputUtf8);
bool IsSupportedFile(const std::filesystem::path& path, const PandocReaderSet& readers);

// True when the first block of the file contains a NUL byte, i.e. it is not text
// that Pandoc could parse with an inferred reader. Only meaningful for files with
// no mapped reader; mapped container formats such as DOCX are binary by design.
bool LooksTextIncompatible(const std::filesystem::path& path);
}
