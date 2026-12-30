// A program that is talked to over its standard input and output, a line at a time.
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor::assistant {

class ChildProcess {
public:
    using Line = std::function<void(std::string_view)>;
    // out, error: its lines, each on a thread of its own. ended: its output is over. command: the program, looked for as a shell does, and its arguments.
    // Throws std::runtime_error when it cannot be started.
    ChildProcess(const std::vector<std::string>& command, Line out, Line error, std::function<void()> ended);
    ~ChildProcess();  // asks it to go, and after two seconds makes it
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    bool write(std::string_view text);  // false: it does not listen any more

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace mason::editor::assistant
