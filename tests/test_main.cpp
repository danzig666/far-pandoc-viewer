#include <chrono>
#include <iostream>
#include <string_view>
#include <thread>

#include <windows.h>

void RunQuotingTests();
void RunParserTests();
void RunFileTypeTests();
void RunProcessTests();
void RunDiscoveryTests();
void RunWeavonTests();

namespace
{
// Progress goes out unbuffered so a hang under CTest shows which suite it is in.
void Suite(const char* name, void (*run)())
{
    std::cout << "[ RUN  ] " << name << std::endl;
    run();
    std::cout << "[  OK  ] " << name << std::endl;
}
}

int wmain(const int argc, wchar_t** argv)
{
    if (argc == 2 && std::wstring_view(argv[1]) == L"--sleep")
    {
        std::this_thread::sleep_for(std::chrono::seconds(5));
        return 0;
    }
    // Stand-in for pandoc.exe in the discovery tests: answer --version the way
    // Pandoc does, so that DiscoverPandoc accepts this executable as a candidate.
    if (argc == 2 && std::wstring_view(argv[1]) == L"--version")
    {
        const char version[] = "pandoc.exe 0.0-test-stand-in\r\nFeatures: none\r\n";
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), version, sizeof(version) - 1, &written, nullptr);
        return 0;
    }
    if (argc == 2 && std::wstring_view(argv[1]) == L"--emit")
    {
        const char out[] = "stdout-data";
        const char error[] = "stderr-data";
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), out, sizeof(out) - 1, &written, nullptr);
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), error, sizeof(error) - 1, &written, nullptr);
        return 17;
    }

    try
    {
        Suite("QuotingTests", RunQuotingTests);
        Suite("ParserTests", RunParserTests);
        Suite("FileTypeTests", RunFileTypeTests);
        Suite("ProcessTests", RunProcessTests);
        Suite("DiscoveryTests", RunDiscoveryTests);
        Suite("WeavonTests", RunWeavonTests);
        std::cout << "All Pandoc Viewer tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Test failure: " << error.what() << '\n';
        return 1;
    }
}
