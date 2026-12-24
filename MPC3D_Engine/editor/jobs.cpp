// jobs.cpp - child processes for builds and the game player.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cctype>

#include "jobs.h"

void EditorLog::add(LogKind kind, const std::string &text) {
    std::lock_guard<std::mutex> lock(mutex_);
    lines_.push_back({ kind, text });
    if (lines_.size() > 5000) lines_.erase(lines_.begin(), lines_.begin() + 1000);
    ++version_;
}

std::vector<LogLine> EditorLog::snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    return lines_;
}

void EditorLog::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    lines_.clear();
    ++version_;
}

static LogKind classify(const std::string &line) {
    std::string lower = line;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)tolower(c); });
    if (lower.find("error") != std::string::npos || lower.find("failed") != std::string::npos) return LogError;
    if (lower.find("warning") != std::string::npos) return LogWarning;
    return LogTool;
}

int run_command(const std::string &command, const std::string &cwd, EditorLog &log) {
    SECURITY_ATTRIBUTES sa = { sizeof sa, nullptr, TRUE };
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) return -1;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi = {};
    std::string mutableCommand = command;
    BOOL ok = CreateProcessA(nullptr, &mutableCommand[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                             cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    CloseHandle(writePipe);
    if (!ok) {
        CloseHandle(readPipe);
        log.add(LogError, "Cannot start: " + command);
        return -1;
    }
    std::string pending;
    char buffer[4096];
    DWORD got = 0;
    while (ReadFile(readPipe, buffer, sizeof buffer, &got, nullptr) && got) {
        pending.append(buffer, got);
        size_t nl;
        while ((nl = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, nl);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) log.add(classify(line), line);
            pending.erase(0, nl + 1);
        }
    }
    if (!pending.empty()) log.add(classify(pending), pending);
    CloseHandle(readPipe);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

void *launch_program(const std::string &command, const std::string &cwd) {
    STARTUPINFOA si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    std::string mutableCommand = command;
    if (!CreateProcessA(nullptr, &mutableCommand[0], nullptr, nullptr, FALSE, 0, nullptr,
                        cwd.empty() ? nullptr : cwd.c_str(), &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

bool program_running(void *process) {
    return process && WaitForSingleObject((HANDLE)process, 0) == WAIT_TIMEOUT;
}

void program_stop(void *&process) {
    if (!process) return;
    if (program_running(process)) TerminateProcess((HANDLE)process, 0);
    CloseHandle((HANDLE)process);
    process = nullptr;
}

JobRunner::~JobRunner() { wait(); }

bool JobRunner::start(const std::string &title, std::function<void()> work) {
    if (busy_.load()) return false;
    if (thread_.joinable()) thread_.join();
    title_ = title;
    busy_ = true;
    thread_ = std::thread([this, work]() {
        work();
        busy_ = false;
    });
    return true;
}

void JobRunner::wait() {
    if (thread_.joinable()) thread_.join();
}
