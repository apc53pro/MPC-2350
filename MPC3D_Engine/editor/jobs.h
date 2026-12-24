#pragma once

// Background build jobs and the editor log.

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

enum LogKind { LogInfo, LogGood, LogWarning, LogError, LogTool };

struct LogLine {
    LogKind kind;
    std::string text;
};

class EditorLog {
public:
    void add(LogKind kind, const std::string &text);
    std::vector<LogLine> snapshot();
    void clear();
    unsigned version() const { return version_.load(); }
private:
    std::mutex mutex_;
    std::vector<LogLine> lines_;
    std::atomic<unsigned> version_{ 0 };
};

// Runs a command line, streaming each output line to the log (errors and
// warnings recognized). Blocks. Returns the exit code, or -1 if it could not start.
int run_command(const std::string &command, const std::string &cwd, EditorLog &log);

// Starts a program without waiting. Returns its process handle, or nullptr.
void *launch_program(const std::string &command, const std::string &cwd);
bool program_running(void *process);
void program_stop(void *&process);

class JobRunner {
public:
    ~JobRunner();
    bool busy() const { return busy_.load(); }
    // Runs `work` on a background thread unless a job is already running.
    bool start(const std::string &title, std::function<void()> work);
    const std::string &title() const { return title_; }
    void wait();
private:
    std::thread thread_;
    std::atomic<bool> busy_{ false };
    std::string title_;
};
