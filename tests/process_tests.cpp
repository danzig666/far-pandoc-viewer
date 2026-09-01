#include <filesystem>
#include <string>

#include <windows.h>

#include "process.hpp"
#include "test_support.hpp"

namespace
{
std::filesystem::path CurrentExecutable()
{
    std::wstring buffer(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    TestAssert(length != 0 && length < buffer.size(), "GetModuleFileNameW failed");
    buffer.resize(length);
    return buffer;
}
}

void RunProcessTests()
{
    const auto executable = CurrentExecutable();
    const auto captured = pandoc_viewer::RunProcess(executable, {L"--emit"}, 5000);
    TestAssert(captured.started, "capture child did not start");
    TestAssert(!captured.timedOut, "capture child timed out");
    TestAssert(captured.exitCode == 17, "capture child exit code");
    TestAssert(captured.stdoutUtf8 == "stdout-data", "stdout capture");
    TestAssert(captured.stderrUtf8 == "stderr-data", "stderr capture");

    const auto timeout = pandoc_viewer::RunProcess(executable, {L"--sleep"}, 50);
    TestAssert(timeout.started, "timeout child did not start");
    TestAssert(timeout.timedOut, "timeout child was not terminated");
}
