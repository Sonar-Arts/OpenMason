#include "app/document_header.hpp"

#include "app/ui.hpp"

#include <imgui.h>

namespace mason::editor {

void DocumentHeader::next() {
    if (!std::exchange(first_, false)) ImGui::SameLine();
}

bool DocumentHeader::button(const char* label, const std::string& tip, bool enabled) {
    next();
    ImGui::BeginDisabled(!enabled);
    const bool pressed = ImGui::Button(label);
    ImGui::EndDisabled();
    if (!tip.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip.c_str());
    return pressed;
}

void DocumentHeader::divide() {
    next();
    ImGui::TextDisabled("|");
}

void DocumentHeader::files() {
    if (button("Open...") && actions_.open) actions_.open();
    if (button("Save", {}, front_)) actions_.run("file.save");
    if (button("Save As...", {}, front_)) actions_.run("file.save_as");
    ImGui::BeginDisabled(!front_);
    divide();
    ImGui::EndDisabled();
}

void DocumentHeader::history() {
    const bool undo = front_ && front_->history().can_undo(), redo = front_ && front_->history().can_redo();
    const auto tip = [](const char* what, const std::string& label) { return label.empty() ? "" : what + label; };
    if (button("Undo", undo ? tip("Undo ", front_->history().undo_label()) : "", undo)) actions_.run("edit.undo");
    if (button("Redo", redo ? tip("Redo ", front_->history().redo_label()) : "", redo)) actions_.run("edit.redo");
}

void DocumentHeader::reset_layout() {
    if (button("Reset Layout")) actions_.run("layout.reset");
}

void DocumentHeader::about(const std::string& text) {
    next();
    ImGui::TextDisabled("%s", text.c_str());
}

std::string header_text(const Document& d, const std::string& name) {
    return name + "  -  " + (d.path().empty() ? "(unsaved)" : to_utf8(d.path().filename())) + (d.unsaved() ? " *" : "");
}

}  // namespace mason::editor
