#include "app/java_layout.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>

namespace mason::editor {

namespace {

// What follows "Name=" in a line, up to the next space.
std::string_view field(std::string_view line, std::string_view name) {
    for (std::size_t at = 0; (at = line.find(name, at)) != std::string_view::npos; at += name.size()) {
        if (at > 0 && line[at - 1] != ' ') continue;
        const std::string_view rest = line.substr(at + name.size());
        return rest.substr(0, rest.find(' '));
    }
    return {};
}

ImGuiID number(std::string_view text) {
    ImGuiID out = 0;
    if (text.starts_with("0x")) text.remove_prefix(2);
    std::from_chars(text.data(), text.data() + text.size(), out, 16);
    return out;
}

ImVec2 pair(std::string_view text) {
    int x = 0, y = 0;
    const auto first = std::from_chars(text.data(), text.data() + text.size(), x);
    if (first.ec == std::errc{} && first.ptr != text.data() + text.size()) std::from_chars(first.ptr + 1, text.data() + text.size(), y);
    return {static_cast<float>(x), static_cast<float>(y)};
}

// As that file names a window: "uiPalette" for "Palette###uiPalette".
std::string_view stored(std::string_view window) {
    const std::size_t at = window.find("###");
    return at == std::string_view::npos ? window : window.substr(at + 3);
}

ImGuiID tab_of(const char* window) { return ImHashStr("#TAB", 0, ImHashStr(window)); }

}  // namespace

std::optional<JavaLayout> JavaLayout::find(std::span<const fs::path> files, std::span<const JavaPanel> panels) {
    if (panels.empty()) return std::nullopt;
    for (const fs::path& file : files) {
        const auto text = read_file(file);
        auto layout = text ? parse(*text, panels) : std::nullopt;
        if (!layout) continue;
        layout->file_ = file;
        return layout;
    }
    return std::nullopt;
}

std::optional<JavaLayout> JavaLayout::parse(std::string_view ini, std::span<const JavaPanel> panels) {
    struct Place {
        ImGuiID node = 0;
        int order = 0;
    };
    std::map<std::string, Place, std::less<>> places;
    std::map<ImGuiID, Node> all;
    std::vector<ImGuiID> order;  // a node's first child is written before its second
    std::string window;
    bool docking = false;
    while (!ini.empty()) {
        std::string_view line = ini.substr(0, ini.find('\n'));
        ini.remove_prefix(std::min(ini.size(), line.size() + 1));
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.starts_with('[')) {
            constexpr std::string_view kWindow = "[Window][";
            docking = line.starts_with("[Docking]");
            window = line.starts_with(kWindow) && line.ends_with(']') ? line.substr(kWindow.size(), line.size() - kWindow.size() - 1) : "";
        } else if (!window.empty() && line.starts_with("DockId=")) {
            const std::string_view value = line.substr(7);
            const std::size_t comma = value.find(',');
            Place p{number(value.substr(0, comma)), 0};
            if (comma != std::string_view::npos) std::from_chars(value.data() + comma + 1, value.data() + value.size(), p.order);
            places[window] = p;
        } else if (docking && !field(line, "ID=").empty()) {
            Node n;
            n.id = number(field(line, "ID="));
            n.parent = number(field(line, "Parent="));
            n.shown = number(field(line, "Selected="));
            n.size = pair(field(line, n.parent ? "SizeRef=" : "Size="));
            n.middle = field(line, "CentralNode=") == "1";
            n.bare = field(line, "NoTabBar=") == "1";
            const std::string_view split = field(line, "Split=");
            n.split = split == "X" || split == "Y" ? split[0] : '\0';
            if (all.emplace(n.id, n).second) order.push_back(n.id);
        }
    }

    // The dock space that holds most of them.
    const auto root_of = [&](ImGuiID id) -> ImGuiID {
        for (std::size_t steps = 0; steps <= all.size(); ++steps) {
            const auto it = all.find(id);
            if (it == all.end()) return 0;
            if (it->second.parent == 0) return id;
            id = it->second.parent;
        }
        return 0;
    };
    std::map<ImGuiID, int> votes;
    for (const JavaPanel& p : panels) {
        const auto it = places.find(stored(p.java));
        if (const ImGuiID root = it == places.end() ? 0 : root_of(it->second.node)) ++votes[root];
    }
    if (votes.empty()) return std::nullopt;
    const ImGuiID root = std::ranges::max_element(votes, {}, &std::pair<const ImGuiID, int>::second)->first;

    JavaLayout out;
    std::map<ImGuiID, std::size_t> at{{root, 0}};
    out.nodes_.push_back(all[root]);
    for (std::size_t i = 0; i < out.nodes_.size(); ++i) {
        for (const ImGuiID id : order) {
            if (all[id].parent != out.nodes_[i].id) continue;
            at[id] = out.nodes_.size();
            out.nodes_[i].children.push_back(out.nodes_.size());
            out.nodes_.push_back(all[id]);
        }
        if (const std::size_t n = out.nodes_[i].children.size(); n != 0 && (n != 2 || !out.nodes_[i].split)) return std::nullopt;
    }
    for (const JavaPanel& p : panels) {
        const auto place = places.find(stored(p.java));
        const auto node = place == places.end() ? at.end() : at.find(place->second.node);
        if (node == at.end() || !out.nodes_[node->second].children.empty()) out.homeless_.push_back(p.panel);
        else out.nodes_[node->second].panels.push_back(p);
    }
    for (Node& n : out.nodes_) std::ranges::stable_sort(n.panels, {}, [&](const JavaPanel& p) { return places.find(stored(p.java))->second.order; });
    // The first panel a workspace names is its middle; the Java editor's may have lost its place.
    const auto middle = std::ranges::find_if(out.nodes_, [](const Node& n) { return n.middle && !n.panels.empty(); });
    if (middle == out.nodes_.end()) {
        for (Node& n : out.nodes_) n.middle = std::ranges::contains(n.panels, std::string_view(panels.front().java), &JavaPanel::java);
    }
    return out;
}

bool JavaLayout::used(std::size_t node) const {
    const Node& n = nodes_[node];
    return !n.panels.empty() || std::ranges::any_of(n.children, [this](std::size_t c) { return used(c); });
}

bool JavaLayout::holds_middle(std::size_t node) const {
    const Node& n = nodes_[node];
    return (n.middle && !n.panels.empty()) || std::ranges::any_of(n.children, [this](std::size_t c) { return holds_middle(c); });
}

void JavaLayout::split(std::size_t node, ImGuiID into, float scale_x, float scale_y, std::size_t last, std::span<const char* const> homeless) const {
    const Node& n = nodes_[node];
    if (n.children.empty()) {
        std::vector<const char*> tabs;
        for (const JavaPanel& p : n.panels) tabs.push_back(p.panel);
        if (node == last) tabs.insert(tabs.end(), homeless.begin(), homeless.end());
        Workspaces::dock_tabs(into, tabs);
        const auto front = std::ranges::find_if(n.panels, [&](const JavaPanel& p) { return tab_of(p.java) == n.shown; });
        Workspaces::show_first(into, front == n.panels.end() ? tabs.front() : front->panel);
        if (ImGuiDockNode* const leaf = ImGui::DockBuilderGetNode(into); leaf && n.bare && tabs.size() == 1) leaf->SetLocalFlags(leaf->LocalFlags | ImGuiDockNodeFlags_NoTabBar);
        return;
    }
    const std::size_t a = n.children[0], b = n.children[1];
    if (!used(a) || !used(b)) return split(used(a) ? a : b, into, scale_x, scale_y, last, homeless);
    const bool across = n.split == 'X';
    const auto length = [&](ImVec2 v) { return across ? v.x : v.y; };
    // The one without the middle keeps its size.
    const std::size_t side = holds_middle(a) ? b : a;
    const float room = std::max(1.f, length(ImGui::DockBuilderGetNode(into)->Size) - ImGui::GetStyle().DockingSeparatorSize);
    const float both = std::max(1.f, length(nodes_[a].size) + length(nodes_[b].size));
    const bool fixed = holds_middle(node);
    const float wanted = fixed ? (length(nodes_[side].size) * (across ? scale_x : scale_y) + 0.5f) / room : length(nodes_[side].size) / both;
    const ImGuiDir way = across ? (side == a ? ImGuiDir_Left : ImGuiDir_Right) : (side == a ? ImGuiDir_Up : ImGuiDir_Down);
    ImGuiID rest = 0;
    const ImGuiID kept = ImGui::DockBuilderSplitNode(into, way, std::clamp(wanted, 0.05f, 0.8f), nullptr, &rest);
    split(side, kept, scale_x, scale_y, last, homeless);
    split(side == a ? b : a, rest, scale_x, scale_y, last, homeless);
}

void JavaLayout::build(ImGuiID dock_space, ImVec2 size) const {
    const float display = ImGui::GetStyle().FontScaleDpi;
    const auto scale = [&](float now, float then) { return then > 0 ? std::min(display, now / then) : display; };
    std::size_t last = 0;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        if (!nodes_[i].panels.empty() && (!nodes_[i].middle || nodes_[last].panels.empty())) last = i;
    }
    split(0, dock_space, scale(size.x, nodes_[0].size.x), scale(size.y, nodes_[0].size.y), last, homeless_);
}

}  // namespace mason::editor
