#include "references.hpp"

#include <algorithm>

namespace mason::ui::author {

namespace {

void add_overrides(const Node& node, std::vector<Reference>& out) {
    if (node.instance) {
        for (const Override& o : node.instance->overrides) out.push_back({Reference::Kind::kOverride, "document#" + node.id, node.id + "/" + o.target});
        for (const auto& [slot, nodes] : node.instance->slots) for (const auto& c : nodes) add_overrides(*c, out);
    }
    for (const auto& c : node.children) add_overrides(*c, out);
}

bool is_name_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }

// Where "#name" stands in `text` as a whole word, from `at` on.
std::size_t find_handle(std::string_view text, const std::string& handle, std::size_t at = 0) {
    for (at = text.find(handle, at); at != std::string_view::npos; at = text.find(handle, at + 1)) {
        const std::size_t end = at + handle.size();
        if (end == text.size() || !is_name_char(text[end])) return at;
    }
    return at;
}

// Whether a string literal in the line has the handle in it.
bool mentions(std::string_view line, const std::string& handle) {
    for (std::size_t at = find_handle(line, handle); at != std::string_view::npos; at = find_handle(line, handle, at + 1)) {
        if (line.substr(0, at).find_first_of("\"'") != std::string_view::npos) return true;
    }
    return false;
}

}  // namespace

std::string_view name(Reference::Kind k) {
    static constexpr std::string_view kNames[] = {"CLIP_TRACK", "GRAPH_TARGET", "OVERRIDE", "STATE_MACHINE"};
    return kNames[static_cast<std::size_t>(k)];
}

std::vector<Reference> references(const Archive& a) {
    std::vector<Reference> out;
    for (const auto& [id, clip] : a.animations) {
        for (std::size_t i = 0; i < clip.tracks.size(); i++) out.push_back({Reference::Kind::kClipTrack, "animations/" + id + "#tracks/" + std::to_string(i), clip.tracks[i].target});
    }
    for (const auto& [id, m] : a.state_machines) if (m.element) out.push_back({Reference::Kind::kStateMachine, "animations/" + id + ".states#element", *m.element});
    for (const auto& [id, graph] : a.graphs) {
        const auto targets = [&](const std::vector<GraphNode>& nodes, const std::string& where) {
            for (const GraphNode& n : nodes) {
                const auto target = n.props.find("target");
                if (target != n.props.end() && target->second.string() != nullptr) out.push_back({Reference::Kind::kGraphTarget, where + n.id, *target->second.string()});
            }
        };
        targets(graph.nodes, "graphs/" + id + "#nodes/");
        for (const GraphFunction& f : graph.functions) targets(f.nodes, "graphs/" + id + "#functions/" + f.id + "/");
    }
    add_overrides(*a.document.root, out);
    return out;
}

std::vector<Diagnostic> unresolved(const Archive& a, const std::function<bool(const std::string& key)>& exists) {
    std::vector<Diagnostic> out;
    for (const Reference& r : references(a)) {
        if (!exists(r.target)) out.push_back({Diagnostic::Severity::kWarning, "OVERRIDE_TARGET_MISSING", r.target, std::string(name(r.kind)) + " at " + r.where + " names an element that does not exist"});
    }
    return out;
}

RenameImpact rename_impact(const Archive& a, std::string_view node, const std::string& new_name) {
    RenameImpact out;
    bool found = false;
    each_node(*a.document.root, [&](const Node& n) {
        if (!found && n.id == node) out.old_name = n.name, found = true;
    });
    if (out.old_name.empty() || out.old_name == new_name) return out;
    const std::string handle = "#" + out.old_name, renamed = "#" + new_name;
    for (const auto& [id, sheet] : a.styles) {
        Sheet changed = sheet;
        const std::size_t before = out.rules.size();
        for (std::size_t i = 0; i < changed.rules.size(); i++) {
            std::string& selector = changed.rules[i].selector;
            std::size_t at = find_handle(selector, handle);
            if (at == std::string::npos) continue;
            out.rules.push_back(id + "#rules/" + std::to_string(i));
            for (; at != std::string::npos; at = find_handle(selector, handle, at + renamed.size())) selector.replace(at, handle.size(), renamed);
        }
        if (out.rules.size() > before) out.sheets.emplace(id, std::move(changed));
    }
    for (const auto& [id, source] : a.scripts) {
        int line = 1;
        for (std::size_t from = 0; from <= source.size(); line++) {
            const std::size_t end = std::min(source.find('\n', from), source.size());
            if (mentions(std::string_view(source).substr(from, end - from), handle)) out.script_mentions.push_back(id + ":" + std::to_string(line));
            from = end + 1;
        }
    }
    return out;
}

}  // namespace mason::ui::author
