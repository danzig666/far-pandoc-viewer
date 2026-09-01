#include "temp_file.hpp"

#include <array>
#include <stdexcept>
#include <string>

#include <objbase.h>
#include <windows.h>

#include "logging.hpp"

namespace pandoc_viewer
{
namespace
{
std::filesystem::path GetPluginTempRoot()
{
    std::wstring buffer(32768, L'\0');
    const auto length = GetTempPathW(static_cast<DWORD>(buffer.size()), buffer.data());
    if (!length || length >= buffer.size())
        throw std::runtime_error("Unable to determine the temporary directory");
    buffer.resize(length);
    const auto root = std::filesystem::path(buffer) / L"FarPandocViewer";
    if (!CreateDirectoryW(root.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        throw std::runtime_error("Unable to create the Pandoc Viewer temporary directory");
    return root;
}

std::wstring NewGuidName()
{
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid)))
        throw std::runtime_error("Unable to create a unique temporary name");
    std::array<wchar_t, 40> buffer{};
    if (!StringFromGUID2(guid, buffer.data(), static_cast<int>(buffer.size())))
        throw std::runtime_error("Unable to format a unique temporary name");
    std::wstring value(buffer.data());
    if (!value.empty() && value.front() == L'{') value.erase(value.begin());
    if (!value.empty() && value.back() == L'}') value.pop_back();
    return L"FarPandocViewer-" + value;
}
}

TemporaryFile::TemporaryFile(const bool markdown)
{
    const auto root = GetPluginTempRoot();
    for (int attempt = 0; attempt != 8; ++attempt)
    {
        auto candidate = root / NewGuidName();
        if (CreateDirectoryW(candidate.c_str(), nullptr))
        {
            directory_ = std::move(candidate);
            path_ = directory_ / (markdown ? L"document.md" : L"document.txt");
            return;
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS)
            break;
    }
    throw std::runtime_error("Unable to reserve a unique temporary directory");
}

TemporaryFile::~TemporaryFile()
{
    if (!path_.empty() && !DeleteFileW(path_.c_str()))
    {
        const auto error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND)
            Log(L"temporary file cleanup failed: " + path_.wstring());
    }
    if (!directory_.empty() && !RemoveDirectoryW(directory_.c_str()))
    {
        const auto error = GetLastError();
        if (error != ERROR_PATH_NOT_FOUND)
            Log(L"temporary directory cleanup failed: " + directory_.wstring());
    }
}
}
