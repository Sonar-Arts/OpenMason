#include "plugin/logic.hpp"

#include "mason/lua_host.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <random>
#include <set>
#include <stdexcept>
#include <thread>

namespace mason::editor {

namespace {

constexpr std::size_t kMemory = 64u * 1024 * 1024;
constexpr std::string_view kNoteCommand = "#command";  // from the prelude: a command has a handler
constexpr auto kDeadline = std::chrono::seconds(2);

// mason.on(event, fn), mason.command(id, fn), and mason.<namespace>.<name>(arguments) for every host function.
constexpr std::string_view kPrelude = R"lua(
local host, commands, events = __host, {}, {}
__host, __cenda_traceback = nil, nil
local function checked(name, fn)
  if type(name) ~= "string" or type(fn) ~= "function" then error("needs a name and a function", 3) end
end
mason = setmetatable({
  on = function(event, fn)
    checked(event, fn)
    events[event] = events[event] or {}
    table.insert(events[event], fn)
  end,
  command = function(id, fn)
    checked(id, fn)
    commands[id] = fn
    host("#command", { id = id })
  end,
}, { __index = function(_, space)
  return setmetatable({}, { __index = function(_, name)
    return function(arguments) return host(space .. "." .. name, arguments or {}) end
  end })
end })
function __command(id) commands[id]() end
function __event(name, payload) for _, fn in ipairs(events[name] or {}) do fn(payload) end end
)lua";

class LuaLogic final : public PluginLogic {
public:
    LuaLogic(std::string source, std::string file, HostCall host)
        : source_(std::move(source)), file_(std::move(file)), host_(std::move(host)),
          owned_(cl_state_new_seeded(kMemory, std::random_device{}()), cl_state_close), state_(owned_.get()), buffer_(4096) {
        if (!state_) throw std::runtime_error("no memory for a script");
        cl_set_host_buffer(state_, buffer_.data(), static_cast<int32_t>(buffer_.size()));
        // The callback gets an integer back: this object.
        check(cl_register_host_v(state_, 0, "__host", &LuaLogic::upcall, static_cast<int64_t>(reinterpret_cast<intptr_t>(this))));
        check(cl_run(state_, kPrelude.data(), kPrelude.size(), "=mason", 0));
        command_ = cl_ref_function(state_, 0, "__command");
        event_ = cl_ref_function(state_, 0, "__event");
        check(cl_run(state_, "__command, __event = nil, nil", 29, "=mason", 0));
        watchdog_ = std::thread([this] { watch(); });
    }

    ~LuaLogic() override {
        {
            const std::scoped_lock lock(mutex_);
            stop_ = true;
        }
        wake_.notify_all();
        if (watchdog_.joinable()) watchdog_.join();
    }
    LuaLogic(const LuaLogic&) = delete;
    LuaLogic& operator=(const LuaLogic&) = delete;

    void start() override { check(cl_run(state_, source_.data(), source_.size(), ("@" + file_).c_str(), 0)); }
    bool handles_command(std::string_view id) const override { return commands_.contains(std::string(id)); }
    void command(std::string_view id) override { call(command_, {Value(id)}); }
    void event(std::string_view name, const Value& payload) override { call(event_, {Value(name), payload}); }

private:
    void call(int32_t function, const std::vector<Value>& arguments) {
        std::vector<std::uint8_t> bytes;
        for (const Value& a : arguments) encode(a, bytes);
        const std::uint8_t* out = nullptr;
        int32_t length = 0, count = 0;
        check(cl_call_v(state_, function, bytes.data(), static_cast<int32_t>(bytes.size()), static_cast<int32_t>(arguments.size()),
                        0, &out, &length, &count));
    }

    void check(int32_t status) const {
        if (status == CL_ERR_DEADLINE) throw std::runtime_error(file_ + " took too long and was stopped");
        if (status != CL_OK) throw std::runtime_error(cl_last_error(state_));
    }

    static int32_t upcall(int64_t self, const std::uint8_t* arguments, int32_t length, int32_t count) {
        return reinterpret_cast<LuaLogic*>(static_cast<intptr_t>(self))->serve({arguments, static_cast<std::size_t>(length)}, count);
    }

    // Results, or an error message, go into the buffer. No exception may reach Lua.
    int32_t serve(std::span<const std::uint8_t> bytes, int32_t count) {
        std::vector<std::uint8_t> out;
        int32_t results = 1;
        try {
            std::size_t at = 0;
            const Value function = count > 0 ? decode(bytes, at) : Value();
            const Value arguments = count > 1 ? decode(bytes, at) : Value(Object{});
            const std::string name = function.as_string();
            if (name == kNoteCommand) {
                commands_.insert(arguments["id"].as_string());
                results = 0;
            } else {
                encode(host_(name, arguments), out);
            }
        } catch (const std::exception& e) {
            const std::string_view why = e.what();
            out.assign(why.begin(), why.end());
            out.push_back(0);
            results = -1;
        }
        if (out.size() > buffer_.size()) {
            buffer_.resize(out.size() * 2);
            cl_set_host_buffer(state_, buffer_.data(), static_cast<int32_t>(buffer_.size()));
        }
        if (!out.empty()) std::memcpy(buffer_.data(), out.data(), out.size());
        return results;
    }

    void watch() {
        std::uint64_t seen = 0;
        auto since = std::chrono::steady_clock::now();
        std::unique_lock lock(mutex_);
        while (!wake_.wait_for(lock, std::chrono::milliseconds(100), [this] { return stop_; })) {
            const std::uint64_t token = cl_watch_token(state_);
            const auto now = std::chrono::steady_clock::now();
            if (token != seen) {
                seen = token;
                since = now;
            } else if (token && now - since > kDeadline) {
                cl_interrupt(state_, token);
            }
        }
    }

    std::string source_, file_;
    HostCall host_;
    std::unique_ptr<cl_state, void (*)(cl_state*)> owned_;
    cl_state* state_;
    std::vector<std::uint8_t> buffer_;
    std::set<std::string> commands_;
    int32_t command_ = 0, event_ = 0;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;
    std::thread watchdog_;
};

}  // namespace

std::unique_ptr<PluginLogic> make_lua_logic(std::string source, std::string file, HostCall host) {
    return std::make_unique<LuaLogic>(std::move(source), std::move(file), std::move(host));
}

}  // namespace mason::editor
