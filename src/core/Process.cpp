#include "core/Process.h"

#include <atomic>
#include <cerrno>
#include <iterator>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <fstream>

#include "core/Paths.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace hub {
namespace fs = std::filesystem;

std::string quoteWindowsArg(const std::string& arg) {
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string::npos) return arg;
    std::string out = "\"";
    size_t backslashes = 0;
    for (char c : arg) {
        if (c == '\\') {
            ++backslashes;
            continue;
        }
        if (c == '"') out.append(backslashes * 2 + 1, '\\');
        else out.append(backslashes, '\\');
        backslashes = 0;
        out.push_back(c);
    }
    out.append(backslashes * 2, '\\');
    out.push_back('"');
    return out;
}

#ifdef _WIN32
namespace {
std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
}  // namespace

struct Process::Impl {
    HANDLE process = nullptr;
    DWORD pid = 0;
};

std::unique_ptr<Process> Process::start(const fs::path& exe, const std::vector<std::string>& args, const fs::path& workingDir, const fs::path& logFile,
                                        std::string* error) {
    std::string cmd = quoteWindowsArg(pathToUtf8(exe));
    for (const std::string& a : args) cmd += " " + quoteWindowsArg(a);
    std::wstring wcmd = widen(cmd);
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE out = INVALID_HANDLE_VALUE;
    if (!logFile.empty()) {
        std::error_code ec;
        fs::create_directories(logFile.parent_path(), ec);
        out = CreateFileW(logFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    } else {
        out = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    }
    HANDLE in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in;
    si.hStdOutput = out;
    si.hStdError = out;
    PROCESS_INFORMATION pi{};
    const std::wstring dir = workingDir.empty() ? std::wstring() : workingDir.wstring();
    const BOOL ok = CreateProcessW(exe.c_str(), wcmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
                                   nullptr, dir.empty() ? nullptr : dir.c_str(), &si, &pi);
    const DWORD err = GetLastError();
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
    if (!ok) {
        if (error) *error = "cannot start " + pathToUtf8(exe) + " (error " + std::to_string(err) + ")";
        return nullptr;
    }
    CloseHandle(pi.hThread);
    std::unique_ptr<Process> p(new Process());
    p->impl_ = std::make_unique<Impl>();
    p->impl_->process = pi.hProcess;
    p->impl_->pid = pi.dwProcessId;
    return p;
}

Process::~Process() {
    if (impl_ && impl_->process) CloseHandle(impl_->process);
}

bool Process::running() {
    if (ended_) return false;
    if (WaitForSingleObject(impl_->process, 0) != WAIT_OBJECT_0) return true;
    DWORD code = 0;
    GetExitCodeProcess(impl_->process, &code);
    exitCode_ = static_cast<int>(code);
    ended_ = true;
    return false;
}

int Process::wait() {
    if (!ended_) {
        WaitForSingleObject(impl_->process, INFINITE);
        running();
    }
    return exitCode_;
}

void Process::kill() {
    if (!ended_) TerminateProcess(impl_->process, 1);
}

long Process::pid() const { return static_cast<long>(impl_->pid); }

fs::path findProgram(const std::string& name) {
    wchar_t buf[MAX_PATH * 4];
    const std::wstring w = widen(name);
    if (SearchPathW(nullptr, w.c_str(), L".exe", static_cast<DWORD>(std::size(buf)), buf, nullptr) > 0) return fs::path(buf);
    return {};
}

#else  // ---------------------------------------------------------------- POSIX

struct Process::Impl {
    pid_t pid = -1;
};

std::unique_ptr<Process> Process::start(const fs::path& exe, const std::vector<std::string>& args, const fs::path& workingDir, const fs::path& logFile,
                                        std::string* error) {
    if (!logFile.empty()) {
        std::error_code ec;
        fs::create_directories(logFile.parent_path(), ec);
    }
    // everything the child needs is prepared before fork (no allocation after it)
    const std::string exeText = exe.string();
    std::vector<std::string> argv{exeText};
    argv.insert(argv.end(), args.begin(), args.end());
    std::vector<char*> argp;
    for (std::string& a : argv) argp.push_back(a.data());
    argp.push_back(nullptr);
    const std::string logText = logFile.empty() ? std::string("/dev/null") : logFile.string();
    const std::string dirText = workingDir.string();
    int errPipe[2];
    if (pipe(errPipe) != 0) {
        if (error) *error = "pipe failed";
        return nullptr;
    }
    fcntl(errPipe[1], F_SETFD, FD_CLOEXEC);
    const pid_t pid = fork();
    if (pid < 0) {
        close(errPipe[0]);
        close(errPipe[1]);
        if (error) *error = "fork failed";
        return nullptr;
    }
    if (pid == 0) {
        close(errPipe[0]);
        setsid();  // its own session: closing the hub does not close the editor
        const int in = open("/dev/null", O_RDONLY);
        const int out = open(logText.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (in >= 0) dup2(in, 0);
        if (out >= 0) {
            dup2(out, 1);
            dup2(out, 2);
        }
        if (!dirText.empty() && chdir(dirText.c_str()) != 0) {
            const int e = errno;
            (void)!write(errPipe[1], &e, sizeof(e));
            _exit(127);
        }
        execv(exeText.c_str(), argp.data());
        const int e = errno;
        (void)!write(errPipe[1], &e, sizeof(e));
        _exit(127);
    }
    close(errPipe[1]);
    int childErrno = 0;
    const ssize_t n = read(errPipe[0], &childErrno, sizeof(childErrno));
    close(errPipe[0]);
    if (n == sizeof(childErrno)) {
        waitpid(pid, nullptr, 0);
        if (error) *error = "cannot start " + exeText + ": " + std::strerror(childErrno);
        return nullptr;
    }
    std::unique_ptr<Process> p(new Process());
    p->impl_ = std::make_unique<Impl>();
    p->impl_->pid = pid;
    return p;
}

Process::~Process() = default;

bool Process::running() {
    if (ended_) return false;
    int status = 0;
    const pid_t r = waitpid(impl_->pid, &status, WNOHANG);
    if (r == 0) return true;
    ended_ = true;
    exitCode_ = r > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return false;
}

int Process::wait() {
    if (!ended_) {
        int status = 0;
        const pid_t r = waitpid(impl_->pid, &status, 0);
        ended_ = true;
        exitCode_ = r > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }
    return exitCode_;
}

void Process::kill() {
    if (!ended_) ::kill(impl_->pid, SIGTERM);
}

long Process::pid() const { return static_cast<long>(impl_->pid); }

fs::path findProgram(const std::string& name) {
    const char* path = std::getenv("PATH");
    if (!path) return {};
    std::string all = path;
    size_t start = 0;
    while (start <= all.size()) {
        size_t end = all.find(':', start);
        if (end == std::string::npos) end = all.size();
        fs::path candidate = fs::path(all.substr(start, end - start)) / name;
        if (access(candidate.c_str(), X_OK) == 0) return candidate;
        start = end + 1;
    }
    return {};
}
#endif

int runAndWait(const fs::path& exe, const std::vector<std::string>& args, const fs::path& workingDir, std::string* output, std::string* error) {
    static std::atomic<unsigned> counter{0};
    std::error_code ec;
    const fs::path log = fs::temp_directory_path(ec) / ("me-hub-" + std::to_string(++counter) + "-" + std::to_string(reinterpret_cast<uintptr_t>(&counter) ^ static_cast<uintptr_t>(std::time(nullptr))) + ".log");
    auto p = Process::start(exe, args, workingDir, log, error);
    if (!p) return -1;
    const int code = p->wait();
    if (output) readTextFile(log, *output);
    fs::remove(log, ec);
    return code;
}

}  // namespace hub
