#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "assistant/child_process.hpp"

#include "core/files.hpp"

#include <atomic>
#include <stdexcept>
#include <system_error>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char** environ;
#endif
#endif

namespace mason::editor::assistant {

namespace {

constexpr auto kGrace = std::chrono::seconds(2);

// What a read gives, as lines.
class Lines {
public:
    explicit Lines(ChildProcess::Line take) : take_(std::move(take)) {}
    void add(const char* data, std::size_t size) {
        waiting_.append(data, size);
        std::size_t from = 0;
        for (std::size_t end; (end = waiting_.find('\n', from)) != std::string::npos; from = end + 1) give(std::string_view(waiting_).substr(from, end - from));
        waiting_.erase(0, from);
    }
    void finish() {
        if (!waiting_.empty()) give(waiting_);
    }

private:
    void give(std::string_view line) {
        if (line.ends_with('\r')) line.remove_suffix(1);
        take_(line);
    }
    ChildProcess::Line take_;
    std::string waiting_;
};

}  // namespace

#ifdef _WIN32

struct ChildProcess::State {
    HANDLE process = nullptr, input = nullptr, output = nullptr, errors = nullptr;
    std::thread reads, listens;
    std::atomic<bool> stopping = false;
    std::atomic<int> reading = 2;  // threads

    static void close(HANDLE& h) {
        if (h) CloseHandle(h);
        h = nullptr;
    }
    void read_all(HANDLE from, Lines lines) {
        char data[4096];
        DWORD n = 0;
        while (!stopping && ReadFile(from, data, sizeof data, &n, nullptr) && n > 0) lines.add(data, n);
        lines.finish();
        --reading;
    }
    // As CommandLineToArgvW takes it apart again.
    static std::wstring quoted(const std::vector<std::string>& command) {
        std::wstring out;
        for (const std::string& c : command) {
            const std::wstring w = from_utf8(c).native();
            if (!out.empty()) out += L' ';
            if (!w.empty() && w.find_first_of(L" \t\"") == std::wstring::npos) {
                out += w;
                continue;
            }
            out += L'"';
            std::size_t slashes = 0;
            for (const wchar_t ch : w) {
                if (ch == L'\\') {
                    ++slashes;
                    continue;
                }
                out.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
                slashes = 0;
                out += ch;
            }
            out.append(slashes * 2, L'\\');
            out += L'"';
        }
        return out;
    }
};

ChildProcess::ChildProcess(const std::vector<std::string>& command, Line out, Line error, std::function<void()> ended) : state_(std::make_unique<State>()) {
    State& s = *state_;
    SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE its_input = nullptr, its_output = nullptr, its_errors = nullptr;
    const auto pipe = [&](HANDLE& read, HANDLE& write, HANDLE& ours) {
        return CreatePipe(&read, &write, &inherited, 0) && SetHandleInformation(ours, HANDLE_FLAG_INHERIT, 0);
    };
    const bool piped = pipe(its_input, s.input, s.input) && pipe(s.output, its_output, s.output) && pipe(s.errors, its_errors, s.errors);
    STARTUPINFOW start{};
    start.cb = sizeof start;
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = its_input;
    start.hStdOutput = its_output;
    start.hStdError = its_errors;
    PROCESS_INFORMATION made{};
    std::wstring line = State::quoted(command);
    const bool started = piped && CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &made);
    const DWORD why = GetLastError();
    for (HANDLE* const h : {&its_input, &its_output, &its_errors}) State::close(*h);
    if (!started) {
        for (HANDLE* const h : {&s.input, &s.output, &s.errors}) State::close(*h);
        throw std::runtime_error("Cannot run program \"" + command.front() + "\": " + std::system_category().message(static_cast<int>(why)));
    }
    CloseHandle(made.hThread);
    s.process = made.hProcess;
    s.reads = std::thread([&s, out = std::move(out), ended = std::move(ended)] {
        s.read_all(s.output, Lines(out));
        ended();
    });
    s.listens = std::thread([&s, error = std::move(error)] { s.read_all(s.errors, Lines(error)); });
}

ChildProcess::~ChildProcess() {
    State& s = *state_;
    State::close(s.input);  // a server of this kind ends with its input
    if (WaitForSingleObject(s.process, static_cast<DWORD>(std::chrono::milliseconds(kGrace).count())) != WAIT_OBJECT_0) TerminateProcess(s.process, 1);
    // Something it started may still hold the pipes.
    s.stopping = true;
    for (int tries = 0; s.reading > 0; ++tries) {
        if (tries > 10) {
            for (std::thread* const t : {&s.reads, &s.listens}) CancelSynchronousIo(t->native_handle());
        }
        Sleep(5);
    }
    s.reads.join();
    s.listens.join();
    for (HANDLE* const h : {&s.output, &s.errors, &s.process}) State::close(*h);
}

bool ChildProcess::write(std::string_view text) {
    while (!text.empty()) {
        DWORD n = 0;
        if (!WriteFile(state_->input, text.data(), static_cast<DWORD>(text.size()), &n, nullptr)) return false;
        text.remove_prefix(n);
    }
    return true;
}

#else

struct ChildProcess::State {
    pid_t process = 0;
    int input = -1, output = -1, errors = -1;
    int stop[2] = {-1, -1};  // its other end closed: the threads are to end, even while something the program started holds the pipes
    std::thread reads, listens;

    ~State() {
        for (int* const fd : {&input, &output, &errors, &stop[0], &stop[1]}) close(*fd);
    }
    static void close(int& fd) {
        if (fd >= 0) ::close(fd);
        fd = -1;
    }
    static bool pipe(int& read, int& write) {
        int ends[2];
        if (::pipe(ends) != 0) return false;
        for (const int fd : ends) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        read = ends[0], write = ends[1];
        return true;
    }
    static char** environment() {
#ifdef __APPLE__
        return *_NSGetEnviron();
#else
        return environ;
#endif
    }
    void read_all(int from, Lines lines) const {
        char data[4096];
        for (;;) {
            pollfd waits[2] = {{from, POLLIN, 0}, {stop[0], POLLIN, 0}};
            if (::poll(waits, 2, -1) < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (waits[0].revents != 0) {
                const ssize_t n = ::read(from, data, sizeof data);
                if (n > 0) lines.add(data, static_cast<std::size_t>(n));
                else if (n == 0 || errno != EINTR) break;
            } else if (waits[1].revents != 0) {
                break;
            }
        }
        lines.finish();
    }
    bool gone_within(std::chrono::milliseconds patience) {
        for (const auto until = std::chrono::steady_clock::now() + patience;;) {
            const pid_t r = ::waitpid(process, nullptr, WNOHANG);
            if (r == process || (r < 0 && errno != EINTR)) return true;
            if (std::chrono::steady_clock::now() > until) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
};

ChildProcess::ChildProcess(const std::vector<std::string>& command, Line out, Line error, std::function<void()> ended) : state_(std::make_unique<State>()) {
    State& s = *state_;
    int its_input = -1, its_output = -1, its_errors = -1;
    int why = 0;
    if (!State::pipe(its_input, s.input) || !State::pipe(s.output, its_output) || !State::pipe(s.errors, its_errors) || !State::pipe(s.stop[0], s.stop[1])) why = errno;
    if (why == 0) {
        std::signal(SIGPIPE, SIG_IGN);  // writing to a program that has ended is an error here, not the editor's end
        std::vector<std::string> copy = command;
        std::vector<char*> arguments;
        for (std::string& c : copy) arguments.push_back(c.data());
        arguments.push_back(nullptr);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, its_input, STDIN_FILENO);
        posix_spawn_file_actions_adddup2(&actions, its_output, STDOUT_FILENO);
        posix_spawn_file_actions_adddup2(&actions, its_errors, STDERR_FILENO);
        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);
        sigset_t standard;
        sigemptyset(&standard);
        sigaddset(&standard, SIGPIPE);
        posix_spawnattr_setsigdefault(&attributes, &standard);
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
        why = posix_spawnp(&s.process, arguments.front(), &actions, &attributes, arguments.data(), State::environment());
        posix_spawnattr_destroy(&attributes);
        posix_spawn_file_actions_destroy(&actions);
    }
    for (int* const fd : {&its_input, &its_output, &its_errors}) State::close(*fd);
    if (why != 0) throw std::runtime_error("Cannot run program \"" + command.front() + "\": " + std::generic_category().message(why));
    s.reads = std::thread([&s, out = std::move(out), ended = std::move(ended)] {
        s.read_all(s.output, Lines(out));
        ended();
    });
    s.listens = std::thread([&s, error = std::move(error)] { s.read_all(s.errors, Lines(error)); });
}

ChildProcess::~ChildProcess() {
    State& s = *state_;
    ::kill(s.process, SIGTERM);
    if (!s.gone_within(kGrace)) {
        ::kill(s.process, SIGKILL);
        while (::waitpid(s.process, nullptr, 0) < 0 && errno == EINTR) {
        }
    }
    State::close(s.stop[1]);
    s.reads.join();
    s.listens.join();
}

bool ChildProcess::write(std::string_view text) {
    while (!text.empty()) {
        const ssize_t n = ::write(state_->input, text.data(), text.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        text.remove_prefix(static_cast<std::size_t>(n));
    }
    return true;
}

#endif

}  // namespace mason::editor::assistant
