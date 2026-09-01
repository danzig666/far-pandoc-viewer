#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "filetypes.hpp"
#include "test_support.hpp"

namespace
{
// Writes fixture bytes to a scratch file and reports what the sniff makes of it.
bool SniffBytes(const std::string_view bytes, const wchar_t* name)
{
    const auto path = std::filesystem::temp_directory_path() / name;
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        TestAssert(file.is_open(), "could not create sniff fixture");
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    const auto result = pandoc_viewer::LooksTextIncompatible(path);
    std::error_code error;
    std::filesystem::remove(path, error);
    return result;
}

void RunBinarySniffTests()
{
    TestAssert(!SniffBytes("# Heading\r\n\r\nplain text\r\n", L"pv-test-text.tmp"),
        "text fixture was treated as binary");

    const std::string executableHeader("MZ\x90\x00\x03\x00\x00\x00", 8);
    TestAssert(SniffBytes(executableHeader, L"pv-test-binary.tmp"),
        "binary fixture was not detected");

    TestAssert(!SniffBytes({}, L"pv-test-empty.tmp"),
        "empty file must not be reported as binary");

    TestAssert(!pandoc_viewer::LooksTextIncompatible(
                   std::filesystem::temp_directory_path() / L"pv-test-missing-file.tmp"),
        "a missing file must not be reported as binary");
}
}

void RunFileTypeTests()
{
    for (const auto* name : {L"report.docx", L"REPORT.DOCX", L"Report.DocX"})
    {
        const auto type = pandoc_viewer::FindFileType(name);
        TestAssert(type.has_value() && type->pandocReader == L"docx", "DOCX case mapping failed");
    }
    TestAssert(!pandoc_viewer::FindFileType(L"report.pdf").has_value(), "PDF was incorrectly mapped");

    const auto readers = pandoc_viewer::ParsePandocFormatList(
        "biblatex\r\ncommonmark\ndocx\nepub\nhtml\nlatex\nmarkdown\nodt\norg\nrst\nrtf\n");
    TestAssert(readers.size() == 11, "Pandoc reader list size");
    TestAssert(readers.find(L"docx") != readers.end(), "Pandoc reader list missing docx");
    TestAssert(pandoc_viewer::IsSupportedFile(L"REPORT.DOCX", readers), "supported DOCX rejected");
    TestAssert(!pandoc_viewer::IsSupportedFile(L"report.pptx", readers), "unavailable PPTX accepted");

    RunBinarySniffTests();
}
