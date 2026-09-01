#pragma once

#include <filesystem>

namespace pandoc_viewer
{
class TemporaryFile
{
public:
    explicit TemporaryFile(bool markdown);
    ~TemporaryFile();

    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;
    TemporaryFile(TemporaryFile&&) = delete;
    TemporaryFile& operator=(TemporaryFile&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
    [[nodiscard]] bool valid() const noexcept { return !path_.empty(); }

private:
    std::filesystem::path directory_;
    std::filesystem::path path_;
};
}
