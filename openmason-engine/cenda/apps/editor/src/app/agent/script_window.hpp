// "Scripting": a window of its own to write, keep and run scripts (Lua with the `om` API, or batches of operations as JSON) on what is open: what
// run_lua_script and run_model_ops do for agents, one step to undo. The library is the one agents have.
#pragma once

#include "core/files.hpp"
#include "core/value.hpp"

#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace mason::editor {

class ScriptWindow {
public:
    struct Entry {
        std::string name;
        bool example = false;  // comes with the editor: it can only be read
    };
    // Those that can fail throw std::exception with the reason.
    struct Around {
        std::string folder;  // of the library, for a tooltip
        std::function<std::vector<Entry>()> list;
        std::function<std::string(const std::string& name)> read;
        std::function<std::string(const std::string& name, const std::string& source, bool over)> save;  // the name it has now
        std::function<void(const std::string& name)> remove;
        // {ok, error: {error, hint, opIndex, line}, stdout, summary, files}. run is called on a thread of its own.
        std::function<Value(const std::string& name, const std::string& source, int seconds)> run;
        std::function<Value(const std::string& source)> validate;
    };
    explicit ScriptWindow(Around around) : around_(std::move(around)) {}

    void show() { open_ = true; }
    void show(const std::string& script) { open_ = true, load(script); }
    void hide() { open_ = false; }
    bool is_open() const { return open_; }
    void draw();

private:
    struct Outcome {
        bool ok = false;
        std::string headline, body;
        bool step = false;  // it made one to undo
    };
    void draw_toolbar();
    void draw_library(float height);
    void draw_editor(float height);
    void draw_output();
    void draw_dialogs();
    void run_keys();
    void unless_unsaved(std::function<void()> then);  // runs it at once, or after somebody was asked
    void load(const std::string& name);
    bool save();
    void duplicate(const std::string& name);
    void run();
    void validate();
    bool json() const;
    void rename_as(const char* extension);
    static Outcome outcome_of(const Value& result);
    std::pair<bool, std::optional<Outcome>> now();  // whether one runs, and what came of the last
    void say(Outcome o);
    void fail(const char* what, const std::exception& e) { say({false, what, e.what(), false}); }

    Around around_;
    bool open_ = false, was_open_ = false, placed_ = false;
    std::string source_, seen_, name_ = "untitled.lua", loaded_;  // loaded_: of the library; "" = none
    bool unsaved_ = false;
    int seconds_ = 30;
    float library_width_ = 230, output_height_ = 180;
    std::function<void()> then_;  // once somebody said what becomes of the script
    std::string deleting_;

    std::mutex mutex_;  // of these two, which the running thread writes
    bool running_ = false;
    std::optional<Outcome> outcome_;
    std::jthread worker_;
};

}  // namespace mason::editor
