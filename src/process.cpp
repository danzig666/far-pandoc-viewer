#include "process.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <thread>
#include <vector>

namespace pandoc_viewer
{
namespace
{
constexpr size_t kMaximumCapturedBytes = 4 * 1024 * 1024;

void ReadPipeToString(const HANDLE pipe, std::string& output)
{
    char buffer[8192];
    DWORD read = 0;
    while (ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr) && read)
    {
        if (output.size() < kMaximumCapturedBytes)
        {
            const auto remaining = kMaximumCapturedBytes - output.size();
            output.append(buffer, std::min<size_t>(read, remaining));
        }
    }
}

bool CreateCapturedPipe(UniqueHandle& readHandle, UniqueHandle& writeHandle)
{
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    if (!CreatePipe(&read, &write, &security, 0))
        return false;
    readHandle.reset(read);
    writeHandle.reset(write);
    if (!SetHandleInformation(readHandle.get(), HANDLE_FLAG_INHERIT, 0))
        return false;
    return true;
}
}

std::wstring QuoteWindowsArgument(const std::wstring_view argument)
{
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos)
        return std::wstring(argument);

    std::wstring result;
    result.reserve(argument.size() + 2);
    result.push_back(L'"');

    size_t backslashes = 0;
    for (const auto character : argument)
    {
        if (character == L'\\')
        {
            ++backslashes;
            continue;
        }
        if (character == L'"')
        {
            result.append(backslashes * 2 + 1, L'\\');
            result.push_back(L'"');
            backslashes = 0;
            continue;
        }
        result.append(backslashes, L'\\');
        backslashes = 0;
        result.push_back(character);
    }
    result.append(backslashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

std::wstring BuildWindowsCommandLine(
    const std::filesystem::path& executable,
    const std::vector<std::wstring>& arguments)
{
    auto commandLine = QuoteWindowsArgument(executable.wstring());
    for (const auto& argument : arguments)
    {
        commandLine.push_back(L' ');
        commandLine += QuoteWindowsArgument(argument);
    }
    return commandLine;
}

ProcessResult RunProcess(
    const std::filesystem::path& executable,
    const std::vector<std::wstring>& arguments,
    const DWORD timeoutMs,
    const std::filesystem::path& workingDirectory)
{
    ProcessResult result;
    const auto start = std::chrono::steady_clock::now();

    UniqueHandle stdoutRead;
    UniqueHandle stdoutWrite;
    UniqueHandle stderrRead;
    UniqueHandle stderrWrite;
    if (!CreateCapturedPipe(stdoutRead, stdoutWrite) || !CreateCapturedPipe(stderrRead, stderrWrite))
    {
        result.win32Error = GetLastError();
        return result;
    }

    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    UniqueHandle nullInput(CreateFileW(
        L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!nullInput)
    {
        result.win32Error = GetLastError();
        return result;
    }

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = nullInput.get();
    startup.StartupInfo.hStdOutput = stdoutWrite.get();
    startup.StartupInfo.hStdError = stderrWrite.get();

    SIZE_T attributeBytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
    if (!attributeBytes && GetLastError() != ERROR_INSUFFICIENT_BUFFER)
    {
        result.win32Error = GetLastError();
        return result;
    }
    std::vector<std::byte> attributeStorage(attributeBytes);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeBytes))
    {
        result.win32Error = GetLastError();
        return result;
    }
    struct AttributeListGuard
    {
        LPPROC_THREAD_ATTRIBUTE_LIST value;
        ~AttributeListGuard() { DeleteProcThreadAttributeList(value); }
    } attributeGuard{startup.lpAttributeList};

    HANDLE inheritedHandles[]{nullInput.get(), stdoutWrite.get(), stderrWrite.get()};
    if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        inheritedHandles, sizeof(inheritedHandles), nullptr, nullptr))
    {
        result.win32Error = GetLastError();
        return result;
    }

    PROCESS_INFORMATION process{};
    auto commandLine = BuildWindowsCommandLine(executable, arguments);
    const auto workingDirectoryText = workingDirectory.empty() ? std::wstring{} : workingDirectory.wstring();

    const auto created = CreateProcessW(
        executable.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
        nullptr,
        workingDirectoryText.empty() ? nullptr : workingDirectoryText.c_str(),
        &startup.StartupInfo, &process);

    if (!created)
    {
        result.win32Error = GetLastError();
        return result;
    }

    result.started = true;
    UniqueHandle processHandle(process.hProcess);
    UniqueHandle threadHandle(process.hThread);
    stdoutWrite.reset();
    stderrWrite.reset();
    nullInput.reset();

    UniqueHandle job(CreateJobObjectW(nullptr, nullptr));
    bool assignedToJob = false;
    if (job)
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            assignedToJob = AssignProcessToJobObject(job.get(), processHandle.get()) != FALSE;
    }

    std::thread stdoutThread(ReadPipeToString, stdoutRead.get(), std::ref(result.stdoutUtf8));
    std::thread stderrThread(ReadPipeToString, stderrRead.get(), std::ref(result.stderrUtf8));

    if (ResumeThread(threadHandle.get()) == static_cast<DWORD>(-1))
    {
        result.win32Error = GetLastError();
        if (assignedToJob)
            TerminateJobObject(job.get(), ERROR_PROCESS_ABORTED);
        else
            TerminateProcess(processHandle.get(), ERROR_PROCESS_ABORTED);
    }
    else
    {
        const auto waitResult = WaitForSingleObject(processHandle.get(), timeoutMs);
        if (waitResult == WAIT_TIMEOUT)
        {
            result.timedOut = true;
            if (assignedToJob)
                TerminateJobObject(job.get(), ERROR_TIMEOUT);
            else
                TerminateProcess(processHandle.get(), ERROR_TIMEOUT);
            WaitForSingleObject(processHandle.get(), 5000);
        }
        else if (waitResult == WAIT_FAILED)
        {
            result.win32Error = GetLastError();
            if (assignedToJob)
                TerminateJobObject(job.get(), ERROR_PROCESS_ABORTED);
            else
                TerminateProcess(processHandle.get(), ERROR_PROCESS_ABORTED);
            WaitForSingleObject(processHandle.get(), 5000);
        }
    }

    GetExitCodeProcess(processHandle.get(), &result.exitCode);
    // Close the kill-on-close job before joining the pipe readers so that any
    // descendant that inherited a pipe cannot keep the readers blocked.
    job.reset();
    stdoutThread.join();
    stderrThread.join();
    result.durationMs = static_cast<unsigned long long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    return result;
}
}
