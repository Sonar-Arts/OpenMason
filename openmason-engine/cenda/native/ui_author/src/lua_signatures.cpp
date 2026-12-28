#include "lua_signatures.hpp"

#include "script_check.hpp"

#include <algorithm>
#include <utility>

namespace mason::ui::author {

namespace {

constexpr std::string_view kSpace = " \t\n\v\f\r";

bool name_start(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
bool name_char(char c) { return name_start(c) || (c >= '0' && c <= '9'); }

// Reads a line from the left; each step says whether it was there.
class Scan {
public:
    explicit Scan(std::string_view s) : rest_(s) {}

    bool spaces() {
        const std::size_t n = std::min(rest_.find_first_not_of(kSpace), rest_.size());
        rest_.remove_prefix(n);
        return n > 0;
    }
    bool text(std::string_view word) {
        if (!rest_.starts_with(word)) return false;
        rest_.remove_prefix(word.size());
        return true;
    }
    bool after_spaces(std::string_view word) { return spaces(), text(word); }
    bool name(std::string_view& out) {
        if (rest_.empty() || !name_start(rest_[0])) return false;
        const auto end = std::ranges::find_if_not(rest_, name_char);
        out = rest_.substr(0, static_cast<std::size_t>(end - rest_.begin()));
        rest_.remove_prefix(out.size());
        return true;
    }
    bool parameters(std::string_view& out) {  // "(a, b)"
        if (!after_spaces("(")) return false;
        const std::size_t end = rest_.find(')');
        if (end == std::string_view::npos) return false;
        out = rest_.substr(0, end);
        return true;
    }
    bool at_end() { return spaces(), rest_.empty(); }

private:
    std::string_view rest_;
};

bool is_hook(std::string_view name) {  // what the runtime calls is no node
    return std::ranges::any_of(script_api(), [&](const ApiMember& m) { return m.owner == "module" && m.name == name; });
}

struct Head {
    std::string_view table, name, params;  // table "": a global
};

std::optional<Head> function_head(std::string_view line) {
    Head h;
    Scan field(line), assigned(line), global(line);
    if (field.text("function") && field.spaces() && field.name(h.table) && field.text(".") && field.name(h.name) && field.parameters(h.params)) return h;
    if (assigned.name(h.table) && assigned.text(".") && assigned.name(h.name) && assigned.after_spaces("=") && assigned.after_spaces("function") && assigned.parameters(h.params)) return h;
    h.table = {};
    if (global.text("function") && global.spaces() && global.name(h.name) && global.parameters(h.params)) return h;
    return std::nullopt;
}

std::vector<std::string_view> split(std::string_view s, char at) {
    std::vector<std::string_view> out;
    for (;;) {
        const std::size_t end = s.find(at);
        out.push_back(s.substr(0, end));
        if (end == std::string_view::npos) return out;
        s.remove_prefix(end + 1);
    }
}

// The M of the "return M" a module ends with; empty: none.
std::string_view module_table(const std::vector<std::string_view>& lines) {
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        const std::string_view t = stripped(*it);
        if (t.empty() || t.starts_with("--")) continue;
        Scan s(t);
        std::string_view name;
        if (!s.text("return") || !s.spaces() || !s.name(name)) return {};
        s.after_spaces(";");
        return s.at_end() ? name : std::string_view();
    }
    return {};
}

// {type, rest}: a type ends at the first space outside brackets, so that "table<string, integer>" is one.
std::pair<std::string_view, std::string_view> split_type(std::string_view s) {
    int depth = 0;
    for (std::size_t i = 0; i < s.size(); i++) {
        if (std::string_view("<{([").contains(s[i])) depth++;
        else if (std::string_view(">})]").contains(s[i]) && depth > 0) depth--;
        else if (kSpace.contains(s[i]) && depth == 0) return {s.substr(0, i), stripped(s.substr(i))};
    }
    return {s, {}};
}

// The port type of a LuaLS type; one that may be nil is optional.
Port typed(std::string_view type) {
    Port p;
    type = stripped(type);
    const auto suffix = [&](std::string_view s) {
        if (!type.ends_with(s)) return;
        p.optional = true;
        type.remove_suffix(s.size());
    };
    suffix("?");
    suffix("|nil");
    if (type.starts_with("nil|")) p.optional = true, type.remove_prefix(4);
    if (type.ends_with("[]")) return p.type = PortType::kList, p;
    if (type.starts_with("table") || type.starts_with("{")) return p.type = PortType::kObject, p;
    std::string t(type);
    std::ranges::transform(t, t.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    p.type = t == "boolean" || t == "bool" ? PortType::kBool : t == "integer" || t == "int" ? PortType::kInt : t == "number" ? PortType::kNumber
             : t == "string" ? PortType::kString : PortType::kAny;
    return p;
}

Port parameter(const std::vector<std::string_view>& block, std::string_view name) {
    for (const std::string_view line : block) {
        if (!line.starts_with("@param")) continue;
        const std::string_view rest = stripped(line.substr(6));
        const std::size_t space = rest.find(' ');
        if (space == std::string_view::npos) continue;
        std::string_view named = rest.substr(0, space);
        const bool optional = named.ends_with('?');
        if (optional) named.remove_suffix(1);
        if (named != name) continue;
        const auto [type, doc] = split_type(stripped(rest.substr(space + 1)));
        Port p = typed(type);
        p.name = name;
        p.optional = p.optional || optional;
        p.doc = doc;
        return p;
    }
    return {std::string(name), PortType::kAny, {}, true, "untyped"};
}

Port returned(std::string_view spec, std::size_t index) {
    const auto [type, rest] = split_type(spec);
    const std::size_t end = rest.find_first_of(kSpace);
    const std::string_view word = rest.substr(0, end);
    Port p = typed(type);
    if (is_lua_identifier(word)) {
        p.name = word;
        p.doc = end == std::string_view::npos ? std::string_view() : rest.substr(rest.find_first_not_of(kSpace, end));
    } else {
        p.name = index == 0 ? "result" : "result" + std::to_string(index + 1);
        p.doc = rest;
    }
    return p;
}

}  // namespace

std::string_view stripped(std::string_view s) {
    s.remove_prefix(std::min(s.find_first_not_of(kSpace), s.size()));
    return s.substr(0, s.find_last_not_of(kSpace) + 1);
}

bool is_lua_identifier(std::string_view s) { return !s.empty() && name_start(s[0]) && std::ranges::all_of(s, name_char); }

std::vector<LuaFunction> lua_signatures(std::string_view module, std::string_view source) {
    std::vector<LuaFunction> out;
    const std::vector<std::string_view> lines = split(source, '\n');
    const std::string_view table = module_table(lines);
    std::vector<std::string_view> block;  // the "---" lines above
    for (std::size_t i = 0; i < lines.size(); i++) {
        const std::string_view line = stripped(lines[i]);
        if (line.starts_with("---")) {
            block.push_back(stripped(line.substr(3)));
            continue;
        }
        if (line.empty()) continue;
        const std::vector<std::string_view> above = std::exchange(block, {});
        const auto head = above.empty() ? std::nullopt : function_head(line);
        if (!head || (!head->table.empty() && head->table != table) || is_hook(head->name)
            || std::ranges::none_of(above, [](std::string_view s) { return s.starts_with('@'); })) continue;
        LuaFunction f{std::string(module), std::string(head->name), head->table.empty(), {}, {}, false, {}, static_cast<int>(i) + 1};
        for (const std::string_view p : split(head->params, ',')) if (is_lua_identifier(stripped(p))) f.params.push_back(parameter(above, stripped(p)));
        for (const std::string_view s : above) {
            if (s.starts_with("@return")) f.returns.push_back(returned(stripped(s.substr(7)), f.returns.size()));
            else if (s == "@async" || s.starts_with("@async ")) f.async = true;
            else if (!s.starts_with('@')) f.doc.append(f.doc.empty() ? "" : " ").append(s);
        }
        out.push_back(std::move(f));
    }
    return out;
}

}  // namespace mason::ui::author
