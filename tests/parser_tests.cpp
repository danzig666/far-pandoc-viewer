#include "path_utils.hpp"
#include "test_support.hpp"

void RunParserTests()
{
    std::wstring error;
    auto parsed = pandoc_viewer::ParseCommandLinePayload(L"\"C:\\Test files\\Árvíztűrő dokumentum 01.docx\"", &error);
    TestAssert(parsed.has_value(), "quoted command payload rejected");
    TestEqual(parsed->wstring(), L"C:\\Test files\\Árvíztűrő dokumentum 01.docx", "quoted payload value");

    parsed = pandoc_viewer::ParseCommandLinePayload(L" C:\\Temp\\test.docx ", &error);
    TestAssert(parsed.has_value(), "unquoted command payload rejected");
    TestEqual(parsed->wstring(), L"C:\\Temp\\test.docx", "unquoted payload value");

    parsed = pandoc_viewer::ParseCommandLinePayload(L"\"C:\\Temp\\test.docx\" trailing", &error);
    TestAssert(!parsed.has_value(), "trailing command text accepted");

    parsed = pandoc_viewer::ParseCommandLinePayload(L"", &error);
    TestAssert(!parsed.has_value(), "empty command payload accepted");
}
