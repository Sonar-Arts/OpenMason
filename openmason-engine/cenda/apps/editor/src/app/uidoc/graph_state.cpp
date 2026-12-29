#include "app/uidoc/graph_state.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

GraphCamera& GraphState::view() {
    if (framed_.insert(body).second) frame_all = true;
    return views_[body];
}

bool GraphState::is_chosen(std::string_view node) const { return std::ranges::find(chosen, node) != chosen.end(); }

void GraphState::add(const std::string& node) {
    if (!is_chosen(node)) chosen.push_back(node);
}

void GraphState::choose_only(const std::string& node) {
    chosen = {node};
    comment.clear();
}

void GraphState::jump_to(const std::string& in, const std::string& node) {
    show_body(in);
    choose_only(node);
    frame_node = node;
}

void GraphState::show_body(const std::string& function) {
    if (function == body) return;
    body = function;
    chosen.clear();
    comment.clear();
}

void GraphState::undo() {
    session->undo();
    leave_lost_body();
}

void GraphState::redo() {
    session->redo();
    leave_lost_body();
}

void GraphState::leave_lost_body() {
    if (!session->has_body(body)) show_body("");
}

std::string GraphState::place(const std::string& node) const { return graph() + "#" + (body.empty() ? node : "fn:" + body + "/" + node); }

void GraphState::toggle_breakpoint(const std::string& node) {
    if (running == nullptr) {
        status = "Breakpoints need the running preview (debug build)";
        return;
    }
    running->set_breakpoint(place(node), !has_breakpoint(node));
}

void GraphState::rebound(bool keep_views) {
    if (!session->has_body(body)) body.clear();
    std::erase_if(chosen, [&](const std::string& id) { return session->node(body, id) == nullptr; });
    if (std::ranges::find(session->layout().comments, comment, &author::GraphComment::id) == session->layout().comments.end()) comment.clear();
    if (keep_views) return;
    views_.clear();
    framed_.clear();
}

std::optional<std::string> CommitFields::text(const std::string& id, const std::string& current, float width) {
    const auto [at, fresh] = typed_.try_emplace(id);
    Typed& t = at->second;
    if (fresh || t.shown != current) t.buffer = t.shown = current;
    if (width != 0) ImGui::SetNextItemWidth(width);
    ImGui::InputText(("##" + id).c_str(), &t.buffer);
    return ImGui::IsItemDeactivatedAfterEdit() ? std::optional(t.buffer) : std::nullopt;
}

void status_line(Tone t, const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, tone(t));
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopStyleColor();
}

ImU32 packed(Tone t, float alpha) {
    ImVec4 c = tone(t);
    c.w = alpha;
    return ImGui::ColorConvertFloat4ToU32(c);
}

}  // namespace mason::editor::uiwork
