#include "app/uidoc/ui_header.hpp"

#include "app/cards.hpp"
#include "app/toolbar.hpp"
#include "app/uidoc/ui_workspace.hpp"

namespace mason::editor::uiwork {

namespace {

constexpr const char *kFile = "##uiHeaderFile", *kWindow = "##uiHeaderWindow";

// dim: it has nothing to do; its text says so, and pressing it does nothing.
bool dimmed_button(Toolbar& bar, const char* label, const std::string& tip, bool dim) {
    if (dim) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const bool pressed = bar.button(label, {});
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip.c_str());
    if (dim) ImGui::PopStyleColor();
    return pressed && !dim;
}

}  // namespace

void UiHeader::draw() {
    const UiDocument* const d = w_.shared().doc();
    const bool unsaved = d != nullptr && w_.unsaved(*d), any_unsaved = w_.any_unsaved();
    {
        Toolbar bar(Toolbar::Kind::workspace);
        menu_button(bar, "File", kFile);
        menu_button(bar, "Window", kWindow);
        bar.divide();
        const std::string key = w_.key("file.save");
        if (dimmed_button(bar, "Save", unsaved ? "Save the active UI document" + (key.empty() ? "" : " (" + key + ")") : d == nullptr ? "No UI document open" : "No unsaved changes", !unsaved)) {
            w_.save_active();
        }
        if (dimmed_button(bar, "Save All", any_unsaved ? "Save every open UI document with unsaved changes" : "No unsaved changes", !any_unsaved)) w_.save_all();
        if (dimmed_button(bar, "Export", d == nullptr ? "No UI document open" : "Export the active document as an SBUI for the game", d == nullptr)) w_.export_active();
        draw_right_side(bar, d, unsaved);
    }
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - points(4));  // the line is right below the buttons
    draw_file_menu(d, any_unsaved);
    draw_window_menu(d);
    ImVec4 border = ImGui::GetStyleColorVec4(ImGuiCol_Border);
    border.w = 0.5f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(at, {at.x + ImGui::GetWindowWidth(), at.y}, ImGui::GetColorU32(border));
    ImGui::Dummy({0, points(2)});
}

void UiHeader::menu_button(Toolbar& bar, const char* label, const char* popup) {
    if (!bar.button(label, {})) return;
    popup_at_ = {ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y};
    ImGui::OpenPopup(popup);
}

void UiHeader::draw_right_side(Toolbar& bar, const UiDocument* d, bool unsaved) {
    const UiWorkspace::OwnWindow& own = w_.own_window;
    const bool out = own.is && own.is();
    const char* const label = out ? "Dock Back" : "Pop Out";
    const float button = own.is ? ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2 : 0, pad = points(6), gap = points(12);
    const std::string path = d == nullptr ? "" : (d->path().empty() ? d->title() + " (not saved yet)" : shown_path(w_.shared(), d->path())) + (unsaved ? " *" : "");
    const float text = path.empty() ? 0 : ImGui::CalcTextSize(path.c_str()).x + gap;
    ImGui::SameLine(0, 0);
    const float room = ImGui::GetContentRegionAvail().x;
    if (room < button + pad) return ImGui::NewLine();
    const bool shows = !path.empty() && room > button + text + pad + points(24);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - button - pad - (shows ? text : 0));
    if (shows) {
        // Painted, so that it is in the middle of the row as the labels of the buttons are.
        ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        color.w = 0.85f;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddText({at.x, at.y + (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) / 2}, ImGui::GetColorU32(color), path.c_str());
        ImGui::Dummy({text - gap, ImGui::GetFrameHeight()});
        ImGui::SameLine(0, gap);
    }
    if (!own.is) return ImGui::NewLine();
    const bool can = out || own.can_leave();
    const std::string tip = out ? "Put the UI workspace back into the main window as a tab"
                          : can ? "Open the UI workspace in its own window (you can also drag its tab off)"
                                : "The main window keeps at least one tab: dock the other one back first";
    bar.go_on_here();
    if (dimmed_button(bar, label, tip, !can)) own.toggle();
}

void UiHeader::draw_file_menu(const UiDocument* d, bool any_unsaved) {
    ImGui::SetNextWindowPos(popup_at_, ImGuiCond_Appearing);
    if (!ImGui::BeginPopup(kFile)) return;
    const bool has = d != nullptr;
    if (ImGui::MenuItem("New UI Screen...", w_.key("ui.new").c_str())) w_.create(Template::menu_screen);
    if (ImGui::MenuItem("New UI Component...")) w_.create(Template::button_component);
    if (ImGui::MenuItem("Open UI Document...", w_.key("file.open").c_str())) w_.ask_to_open();
    if (ImGui::MenuItem("Import SBUI into Project...")) w_.reveal(), w_.ask_to_import();
    ImGui::Separator();
    if (ImGui::MenuItem("Save", w_.key("file.save").c_str(), false, has)) w_.save_active();
    if (ImGui::MenuItem("Save As...", "", false, has)) w_.save_active_as();
    if (ImGui::MenuItem("Save All", "", false, any_unsaved)) w_.save_all();
    ImGui::Separator();
    if (ImGui::MenuItem("Export SBUI...", "", false, has)) w_.export_active();
    ImGui::Separator();
    if (ImGui::MenuItem("Close", w_.key("ui.close").c_str(), false, has)) w_.close_active();
    ImGui::EndPopup();
}

void UiHeader::draw_window_menu(const UiDocument* d) {
    ImGui::SetNextWindowPos(popup_at_, ImGuiCond_Appearing);
    if (!ImGui::BeginPopup(kWindow)) return;
    if (const UiWorkspace::OwnWindow& own = w_.own_window; own.is) {
        const bool out = own.is();
        if (ImGui::MenuItem(out ? "Dock Back into Main Window" : "Open in New Window", "", false, out || own.can_leave())) own.toggle();
        ImGui::Separator();
    }
    if (ImGui::MenuItem("Graphs...", "", false, d != nullptr)) w_.open_graphs();
    ImGui::Separator();
    if (ImGui::MenuItem("Reset Layout") && w_.reset_layout) w_.reset_layout();
    ImGui::EndPopup();
}

}  // namespace mason::editor::uiwork
