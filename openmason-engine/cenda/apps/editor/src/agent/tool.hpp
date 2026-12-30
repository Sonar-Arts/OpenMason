// The tools agents call: what each is called, takes and says (agent/tools/<group>.json, compiled in) and the function behind it.
//
// Tools are called on any thread but the editor's own. Whatever touches what is open goes through MainThread (main_thread.hpp).
#pragma once

#include "core/value.hpp"

#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor::agent {

// What a tool refuses, in words that say what to do instead. The caller gets it as the result, marked as an error.
struct Refusal : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Picture {
    std::string png;
};

// What a tool answers: a value, sent as JSON; words, sent as they are; a picture; or a picture with a value about it.
struct Reply {
    Reply(Value v) : value(std::move(v)) {}
    Reply(Object o) : value(std::move(o)) {}
    Reply(Array a) : value(std::move(a)) {}
    Reply(bool b) : value(b) {}
    Reply(Picture p) : picture(std::move(p)) {}
    Reply(Picture p, Value about) : value(std::move(about)), picture(std::move(p)) {}
    static Reply words(std::string text) {
        Reply r{Value(std::move(text))};
        r.plain = true;
        return r;
    }

    std::optional<Value> value;
    std::optional<Picture> picture;
    bool plain = false;
};

// What it throws reaches the caller as an error, with its text.
using Handler = std::function<Reply(const Value& arguments)>;

struct Tool {
    std::string name, description;
    Value schema;  // of its arguments, JSON Schema
    Handler run;
};

struct ToolGroup {
    std::string id, summary;
    std::vector<Tool> tools;

    // Throws std::logic_error when the contract has no such tool: the names there are the only ones.
    Tool& tool(std::string_view name);
    void handle(std::string_view name, Handler run) { tool(name).run = std::move(run); }
};

// The group as the contract has it, without functions.
ToolGroup contract_group(std::string_view id);

// Every group there is, in the order they are listed.
class ToolBox {
public:
    // Throws std::logic_error for a name that is taken and for a tool without a function.
    void add(ToolGroup group);
    const Tool* find(std::string_view name) const;
    const std::vector<ToolGroup>& groups() const { return groups_; }

private:
    std::vector<ToolGroup> groups_;
    std::map<std::string, std::pair<std::size_t, std::size_t>, std::less<>> places_;
};

}  // namespace mason::editor::agent
