#pragma once
// Child processes: the editor of an engine, tar (unpacking engines), git (cloning projects). Output goes to a log
// file (or nowhere), never to a console window. A Process that goes out of scope leaves the program running.
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace hub {

class Process {
public:
    // logFile empty: the output is discarded.
    static std::unique_ptr<Process> start(const std::filesystem::path& exe, const std::vector<std::string>& args,
                                          const std::filesystem::path& workingDir, const std::filesystem::path& logFile, std::string* error);
    ~Process();
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;

    bool running();  // never blocks; reaps the process when it has ended
    int wait();      // blocks until it ends; the exit code (-1: killed or unknown)
    int exitCode() const { return exitCode_; }
    void kill();
    long pid() const;

private:
    Process() = default;
    struct Impl;
    std::unique_ptr<Impl> impl_;
    int exitCode_ = -1;
    bool ended_ = false;
};

// Starts and waits; the output (stdout + stderr) in `output`. Returns the exit code, -1 when it could not start.
int runAndWait(const std::filesystem::path& exe, const std::vector<std::string>& args, const std::filesystem::path& workingDir,
               std::string* output, std::string* error = nullptr);

// Finds a program on PATH ("git", "tar"); empty when it is not there.
std::filesystem::path findProgram(const std::string& name);

// Windows command-line quoting of one argument (CommandLineToArgvW rules); exposed for tests.
std::string quoteWindowsArg(const std::string& arg);

}  // namespace hub
