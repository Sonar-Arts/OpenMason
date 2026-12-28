#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "core/desktop.hpp"

#include "core/log.hpp"

#include <cstdint>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char** environ;
#endif
#endif

namespace mason::editor {
namespace {

void warn_folder(const fs::path& folder, std::string_view reason) {
    log_warning("Cannot show folder {}: {}", to_utf8(folder), reason);
}

#ifndef _WIN32
char** process_environment() {
#ifdef __APPLE__
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

bool start_file_manager(const fs::path& folder) {
    std::string path = to_utf8(folder);
    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (error != 0) {
        warn_folder(folder, std::error_code(error, std::generic_category()).message());
        return false;
    }
    const auto fail = [&](int why) {
        posix_spawn_file_actions_destroy(&actions);
        warn_folder(folder, std::error_code(why, std::generic_category()).message());
        return false;
    };
    if ((error = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0)) != 0 ||
        (error = posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0)) != 0 ||
        (error = posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0)) != 0) {
        return fail(error);
    }
#ifdef __APPLE__
    char program[] = "open";
#else
    char program[] = "xdg-open";
#endif
    char* const arguments[] = {program, path.data(), nullptr};
    pid_t child = 0;
    error = posix_spawnp(&child, program, &actions, nullptr, arguments, process_environment());
    posix_spawn_file_actions_destroy(&actions);
    if (error != 0) {
        warn_folder(folder, std::error_code(error, std::generic_category()).message());
        return false;
    }
    std::thread([child] {
        while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
        }
    }).detach();
    return true;
}
#endif

}  // namespace

bool show_folder(const fs::path& folder) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        warn_folder(folder, ec ? ec.message() : std::string("not a folder"));
        return false;
    }
#ifdef _WIN32
    const auto result = reinterpret_cast<std::intptr_t>(ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        warn_folder(folder, "error " + std::to_string(static_cast<long long>(result)));
        return false;
    }
    return true;
#else
    return start_file_manager(folder);
#endif
}

}  // namespace mason::editor
