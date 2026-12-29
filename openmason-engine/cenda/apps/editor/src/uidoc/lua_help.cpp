#include "uidoc/lua_help.hpp"

#include "lua_signatures.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

using author::ApiMember;
using author::stripped;

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool word_part(char c) { return letter(c) || (c >= '0' && c <= '9'); }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

std::string_view word_at_end(std::string_view s) {
    std::size_t from = s.size();
    while (from > 0 && letter(s[from - 1])) from--;
    return s.substr(from);
}

// "...function M." or "function ", with nothing but blanks before it.
bool names_a_hook(std::string_view before) {
    if (before.ends_with('.')) {
        before.remove_suffix(1);
        std::size_t from = before.size();
        while (from > 0 && word_part(before[from - 1])) from--;
        if (from == before.size() || !letter(before[from])) return false;
        before = before.substr(0, from);
    }
    const auto blank = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    const std::size_t end = before.size();
    while (!before.empty() && blank(before.back())) before.remove_suffix(1);
    if (before.size() == end || !before.ends_with("function")) return false;
    before.remove_suffix(std::string_view("function").size());
    return std::ranges::all_of(before, blank);
}

// Of one owner after the other, each name once.
std::vector<const ApiMember*> starting_with(std::initializer_list<std::string_view> owners, std::string_view prefix) {
    std::vector<const ApiMember*> out;
    for (const std::string_view owner : owners) {
        for (const ApiMember& m : author::script_api()) {
            if (m.owner != owner || m.name.size() < prefix.size()) continue;
            if (!std::ranges::equal(m.name.substr(0, prefix.size()), prefix, {}, lower, lower)) continue;
            if (std::ranges::none_of(out, [&](const ApiMember* o) { return o->name == m.name; })) out.push_back(&m);
        }
    }
    return out;
}

// At commas outside of brackets, without the blanks around.
std::vector<std::string_view> split(std::string_view s) {
    std::vector<std::string_view> out;
    int depth = 0;
    std::size_t from = 0;
    for (std::size_t i = 0; i <= s.size(); i++) {
        if (i < s.size()) {
            if (std::string_view("({<[").contains(s[i])) depth++;
            else if (std::string_view(")}>]").contains(s[i])) depth--;
            if (s[i] != ',' || depth != 0) continue;
        }
        if (const std::string_view part = stripped(s.substr(from, i - from)); !part.empty()) out.push_back(part);
        from = i + 1;
    }
    return out;
}

std::string line(std::initializer_list<std::string_view> parts) {
    std::string out;
    for (const std::string_view p : parts) out += p;
    return out + "\n";
}

std::string function(const std::string& name, const ApiMember& m) {
    std::string out = m.doc.empty() ? "" : line({"---", m.doc}), names;
    for (const std::string_view p : split(m.params)) {
        std::string_view param = p, type = "any";
        if (p.starts_with("...")) {
            param = "...";
            if (p.size() > 3) type = p.substr(3);
        } else if (const std::size_t space = p.find(' '); space != std::string_view::npos) {
            param = p.substr(0, space);
            type = stripped(p.substr(space + 1));
        }
        const bool optional = type.ends_with('?');
        if (optional) type.remove_suffix(1);
        out += line({"---@param ", param, optional ? "? " : " ", type});
        names.append(names.empty() ? "" : ", ").append(param);
    }
    for (const std::string_view r : split(m.returns)) out += line({"---@return ", r});
    return out + "function " + name + "(" + names + ") end\n\n";
}

// "name type, name type" -> "name: type, name: type"
std::string typed(std::string_view params) {
    std::string out;
    for (const std::string_view p : split(params)) {
        const std::size_t space = p.find(' ');
        out.append(out.empty() ? "" : ", ").append(p.substr(0, space));
        if (space != std::string_view::npos) out.append(": ").append(stripped(p.substr(space + 1)));
    }
    return out;
}

}  // namespace

Completion complete_lua(std::string_view line) {
    const std::string_view prefix = word_at_end(line), before = line.substr(0, line.size() - prefix.size());
    Completion out{.members = {}, .prefix = prefix.size()};
    if (before.ends_with("ui.") && (before.size() == 3 || !word_part(before[before.size() - 4]))) {
        out.members = starting_with({"ui"}, prefix);
    } else if (before.ends_with(':') && before.size() > 1 && (word_part(before[before.size() - 2]) || before.ends_with("):"))) {
        std::string_view owner = before.substr(0, before.size() - 1);
        if (owner.ends_with(')')) owner.remove_suffix(1);
        // A name before it, which has a letter somewhere.
        std::size_t from = owner.size();
        bool named = false;
        while (from > 0 && word_part(owner[from - 1])) named |= letter(owner[--from]);
        if (named) out.members = starting_with({"ui.Element", "ui.Canvas", "ui.Handle"}, prefix);
    } else if (names_a_hook(before)) {
        out.members = starting_with({"module"}, prefix);
    }
    if (out.members.size() == 1 && out.members[0]->name == prefix) out.members.clear();
    return out;
}

std::string signature(const ApiMember& m) {
    const std::string name(m.name), returns(m.returns);
    if (m.field) return name + ": " + returns;
    return name + "(" + std::string(m.params) + ")" + (returns.empty() ? "" : " -> " + returns);
}

std::string lua_stubs() {
    std::string out =
        "---@meta\n"
        "-- Open Mason UI scripting API, uiApi " + std::to_string(author::kUiApi) + " (#292). Generated by UiApiStubs from UiApiCatalog: do not edit.\n"
        "-- The sandbox has base (no dofile/loadfile/collectgarbage), coroutine, math, string (no dump),\n"
        "-- table and utf8. require() only loads modules the document declares.\n\n";
    const auto each = [](std::string_view owner, bool fields, const auto& what) {
        for (const ApiMember& m : author::script_api()) {
            if (m.owner == owner && m.field == fields) what(m);
        }
    };
    const auto field = [&](const ApiMember& m) { out += line({"---@field ", m.name, " ", m.returns, m.doc.empty() ? "" : " ", m.doc}); };
    constexpr struct {
        std::string_view type, local, doc;
    } kClasses[] = {
        {"ui.Element", "Element", "A document element, by stable key. Operations on elements outside the script's scope fail."},
        {"ui.Canvas", "Canvas", "The draw surface of a Canvas element. Commands go straight into a native buffer."},
        {"ui.Handle", "Handle", "An awaitable action call, animation or timer."},
        {"ui.Event", "Event", "A UI event delivered to an element handler or on_input."},
    };
    for (const auto& c : kClasses) {
        out += line({"---", c.doc}) + line({"---@class ", c.type});
        each(c.type, true, field);
        out += line({"local ", c.local, " = {}\n"});
        each(c.type, false, [&](const ApiMember& m) { out += function(std::string(c.local) + ":" + std::string(m.name), m); });
    }
    out += "---@class ui.Module\n---A code-behind module: return a table with any of these hooks, or define them as globals.\n";
    each("module", false, [&](const ApiMember& m) {
        out += line({"---@field ", m.name, "? fun(", typed(m.params), ")", m.returns.empty() ? "" : ": ", m.returns, " ", m.doc});
    });
    out += "\n---The ui API of this script's document (scoped to its component instance in a component).\n---@class ui\n";
    each("ui", true, field);
    out += "ui = {}\n\n";
    each("ui", false, [&](const ApiMember& m) { out += function("ui." + std::string(m.name), m); });
    return out;
}

// The standard libraries the sandbox does not have are off, and globals in small letters are allowed: they are the state of an instance.
std::string lua_config() {
    return R"({
  "$schema": "https://raw.githubusercontent.com/LuaLS/vscode-lua/master/setting/schema.json",
  "runtime.version": "Lua 5.4",
  "runtime.builtin": {
    "debug": "disable",
    "io": "disable",
    "os": "disable",
    "package": "disable"
  },
  "workspace.library": [
    "types"
  ],
  "diagnostics.disable": [
    "lowercase-global"
  ],
  "diagnostics.globals": [
    "on_open",
    "on_close",
    "update",
    "on_input",
    "on_reload"
  ]
}
)";
}

void write_lua_stubs(const fs::path& folder) {
    std::string error;
    if (!write_file(folder / kLuaStubs, lua_stubs(), &error) || !write_file(folder / kLuaConfig, lua_config(), &error)) throw std::runtime_error(error);
}

}  // namespace mason::editor::uidoc
