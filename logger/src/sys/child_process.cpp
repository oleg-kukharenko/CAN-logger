#include "sys/child_process.hpp"

#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <system_error>
#include <thread>

namespace canlog {
namespace {

constexpr int kExecFailed = 127;
constexpr mode_t kOutputMode = 0644;
constexpr auto kStopPoll = std::chrono::milliseconds(10);

std::string reason_of(int status) {
    if (WIFEXITED(status)) {
        return "exit status " + std::to_string(WEXITSTATUS(status));
    }
    if (WIFSIGNALED(status)) {
        return "signal " + std::to_string(WTERMSIG(status));
    }
    return "unknown end";
}

}  // namespace

ChildProcess::ChildProcess(const std::vector<std::string>& argv,
                           const std::filesystem::path& output) {
    if (argv.empty()) {
        throw std::system_error(EINVAL, std::generic_category(), "no program");
    }
    // Everything the child needs is made before fork: after it, in a
    // process with threads, only async-signal-safe calls are allowed.
    std::vector<std::vector<char>> storage;
    std::vector<char*> args;
    storage.reserve(argv.size());
    for (const std::string& arg : argv) {
        storage.emplace_back(arg.begin(), arg.end());
        storage.back().push_back('\0');
        args.push_back(storage.back().data());
    }
    args.push_back(nullptr);
    const std::string out = output.string();
    const pid_t parent = ::getpid();
    sigset_t none;
    sigemptyset(&none);

    pid_ = ::fork();
    if (pid_ < 0) {
        throw std::system_error(errno, std::generic_category(), "fork " + argv[0]);
    }
    if (pid_ == 0) {
        // The logger blocks SIGTERM for its signalfd: the child must not
        // inherit that, or it could not be stopped.
        // NOLINTNEXTLINE(concurrency-mt-unsafe): the child has one thread
        ::sigprocmask(SIG_SETMASK, &none, nullptr);
        ::prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (::getppid() != parent) {
            ::_exit(kExecFailed);  // the logger is already gone
        }
        const int in = ::open("/dev/null", O_RDONLY);
        const int fd = ::open(out.c_str(), O_WRONLY | O_CREAT | O_APPEND, kOutputMode);
        if (in < 0 || fd < 0 || ::dup2(in, STDIN_FILENO) < 0 || ::dup2(fd, STDOUT_FILENO) < 0 ||
            ::dup2(fd, STDERR_FILENO) < 0) {
            ::_exit(kExecFailed);
        }
        ::execv(args[0], args.data());
        ::_exit(kExecFailed);
    }
}

ChildProcess::~ChildProcess() {
    if (!ended_) {
        ::kill(pid_, SIGKILL);
        int status = 0;
        while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
        }
    }
}

std::optional<std::string> ChildProcess::poll() {
    if (ended_) {
        return how_;
    }
    int status = 0;
    const pid_t done = ::waitpid(pid_, &status, WNOHANG);
    if (done != pid_) {
        return std::nullopt;
    }
    ended_ = true;
    how_ = reason_of(status);
    return how_;
}

std::string ChildProcess::stop(std::chrono::milliseconds grace) {
    if (poll()) {
        return how_;
    }
    ::kill(pid_, SIGTERM);
    const auto deadline = std::chrono::steady_clock::now() + grace;
    while (std::chrono::steady_clock::now() < deadline) {
        if (poll()) {
            return how_;
        }
        std::this_thread::sleep_for(kStopPoll);
    }
    ::kill(pid_, SIGKILL);
    int status = 0;
    while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
    }
    ended_ = true;
    how_ = reason_of(status) + " (killed after " + std::to_string(grace.count()) + " ms)";
    return how_;
}

}  // namespace canlog
