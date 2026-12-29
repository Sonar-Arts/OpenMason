#include "app/cards.hpp"
#include "app/uidoc/graph_canvas.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

namespace {
constexpr const char* kPopup = "##nodePalette";
constexpr int kMostRows = 200;
}  // namespace

void GraphPalette::open(CanvasPoint at, std::optional<Source> from) {
    at_ = at;
    from_ = std::move(from);
    open_ = focus_ = true;
    query_.clear();
    looked_for_.reset();
}

std::string GraphPalette::draw(GraphState& st) {
    if (std::exchange(open_, false)) ImGui::OpenPopup(kPopup);
    ImGui::SetNextWindowSize({points(320), points(360)});
    if (!ImGui::BeginPopup(kPopup)) return "";
    ImGui::TextDisabled("%s", from_ ? ("Add node and connect to " + from_->port.name).c_str() : "Add node");
    if (std::exchange(focus_, false)) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##paletteSearch", &query_);
    look(st);
    // The arrows and Enter are the list's: ImGui's own focus stays in the search, or Enter would press what it moved to, too.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const bool down = ImGui::IsKeyPressed(ImGuiKey_DownArrow), up = ImGui::IsKeyPressed(ImGuiKey_UpArrow);
    if (down) lit_.move(1);
    if (up) lit_.move(-1);
    int choice = -1;
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) choice = found_.empty() ? -1 : lit_.row();
    if (!from_ && ImGui::Button("Add comment here")) {
        st.session->edit([&](Graphs& e) { return e.add_comment(st.body, at_.x, at_.y, 260, 140, "Comment"); });
        ImGui::CloseCurrentPopup();
    }
    if (ImGui::BeginChild("##paletteList", {0, 0}, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoNav)) {
        const std::string* category = nullptr;
        const int count = static_cast<int>(found_.size()), rows = std::min(count, kMostRows);
        for (int i = 0; i < rows; i++) {
            const author::PaletteEntry& e = found_[static_cast<std::size_t>(i)];
            if (category == nullptr || *category != e.category) {
                category = &e.category;
                ImGui::TextDisabled("%s", category->c_str());
            }
            ImGui::PushID(i);
            if (ImGui::Selectable(("  " + e.title).c_str(), lit_.lit(i))) choice = i;
            if (lit_.lit(i) && (down || up)) ImGui::SetScrollHereY();
            if (ImGui::IsItemHovered() && !e.doc.empty()) ImGui::SetTooltip("%s", e.doc.c_str());
            ImGui::PopID();
        }
        if (count == 0) ImGui::TextDisabled("No matching nodes");
        else if (count > rows) ImGui::TextDisabled("... %d more: keep typing", count - rows);
    }
    ImGui::EndChild();
    ImGui::PopItemFlag();
    std::string added;
    if (choice >= 0) {
        added = add(st, found_[static_cast<std::size_t>(choice)]);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return added;
}

std::string GraphPalette::add(GraphState& st, const author::PaletteEntry& entry) {
    const double x = at_.x - (from_ && !from_->output ? 170 : 0);  // what feeds the dragged input lands to its left
    const std::string id = st.session->edit([&](Graphs& e) { return e.add_node(st.body, entry.kind, entry.props, x, at_.y); });
    if (!from_) return id;
    const std::string port = port_for(from_->port, from_->output, st.ask().ports(st.body, id));
    st.status = port.empty() ? "No compatible port on " + entry.title : st.session->edit([&](Graphs& e) { return e.connect(st.body, from_->node, from_->port.name, id, port); });
    return id;
}

void GraphPalette::look(const GraphState& st) {
    if (looked_for_ == query_ && looked_in_ == st.body) return;
    const bool typed = looked_for_ && *looked_for_ != query_;
    looked_for_ = query_;
    looked_in_ = st.body;
    found_ = st.ask().palette(st.body, query_);
    if (from_) std::erase_if(found_, [&](const author::PaletteEntry& e) { return port_for(from_->port, from_->output, st.session->ports_of(st.body, e)).empty(); });
    lit_.set_count(static_cast<int>(found_.size()));
    if (typed) lit_.set(0);
}

}  // namespace mason::editor::uiwork
