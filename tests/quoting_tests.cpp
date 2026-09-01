#include <array>
#include <string>

#include <windows.h>
#include <shellapi.h>

#include "process.hpp"
#include "test_support.hpp"

using pandoc_viewer::QuoteWindowsArgument;

namespace
{
void AssertRoundTrip(const std::wstring& value)
{
    const auto commandLine = std::wstring(L"dummy.exe ") + QuoteWindowsArgument(value);
    int count = 0;
    auto* arguments = CommandLineToArgvW(commandLine.c_str(), &count);
    TestAssert(arguments != nullptr, "CommandLineToArgvW failed");
    const bool matches = count == 2 && value == arguments[1];
    LocalFree(arguments);
    TestAssert(matches, "quoted argument did not round-trip");
}
}

void RunQuotingTests()
{
    TestEqual(QuoteWindowsArgument(L"simple"), L"simple", "simple quoting");
    TestEqual(QuoteWindowsArgument(L"with spaces"), L"\"with spaces\"", "space quoting");
    TestEqual(QuoteWindowsArgument(L""), L"\"\"", "empty quoting");

    const std::array values{
        std::wstring(L"simple"),
        std::wstring(L"with spaces"),
        std::wstring(L"\"quotes\""),
        std::wstring(L"C:\\backslashes\\file.docx"),
        std::wstring(L"backslash\\\"before quote"),
        std::wstring(L"C:\\folder ending in slash\\"),
        std::wstring(L"árvíztűrő 日本語 документ.docx"),
    };
    for (const auto& value : values)
        AssertRoundTrip(value);
}
