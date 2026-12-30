// The two rows above the canvas: how the document is shown, what is drawn over it, snapping and aligning; then forced states, graphs and the renderer.
#include "app/panel_rows.hpp"
#include "app/uidoc/designer_panel.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"

#include <cmath>
#include <format>

namespace mason::editor::uiwork {

namespace {

// What comes next goes on in this line when it fits there.
void flow(float width) {
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x >= width) return;
    ImGui::NewLine();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 6);
}

void divide() {
    ImGui::SameLine();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine({at.x, at.y + 3}, {at.x, at.y + ImGui::GetFrameHeight() - 3}, widgets::border(0.8f), 1);
    ImGui::Dummy({1, ImGui::GetFrameHeight()});
}

bool close_to(float a, float b) { return std::abs(static_cast<double>(a - b)) < 1e-3; }

void scale_combo(const char* id, const char* prefix, float& value, std::span<const float> options, const char* tip) {
    ImGui::SetNextItemWidth(90);
    if (ImGui::BeginCombo(id, (prefix + short_number(value) + "x").c_str())) {
        for (const float o : options) {
            if (ImGui::Selectable((short_number(o) + "x").c_str(), close_to(o, value))) value = o;
        }
        ImGui::EndCombo();
    }
    widgets::tip(tip);
}

void toggle(const char* id, float size, const widgets::Glyph& glyph, const char* tip, bool& on) {
    if (widgets::icon_button(id, size, glyph, tip, on)) on = !on;
}

}  // namespace

void DesignerPanel::toolbar(UiDocument& d) {
    DocumentView& v = *s_.view();
    Stage& stage = *s_.stage();
    const float h = ImGui::GetFrameHeight();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6, 4});
    const int mode = widgets::segmented_text("##mode", stage.mode() == Stage::Mode::preview ? 1 : 0, {"Design", "Preview"}, h, {glyphs::pencil, glyphs::play});
    if (mode >= 0) stage.set_mode(mode == 1 ? Stage::Mode::preview : Stage::Mode::design);
    widgets::tip("Preview runs the code-behind and graphs against the document's fixtures, with real input.\nNothing it does changes the document.");
    divide();
    frame_controls(v, h);
    divide();
    zoom_control(v);
    divide();
    overlay_controls(h);
    divide();
    snap_controls(h);
    divide();
    align_controls(h);
    ImGui::NewLine();
    const ImVec2 from{ImGui::GetWindowPos().x, ImGui::GetCursorScreenPos().y};
    ImGui::GetWindowDrawList()->AddLine(from, {from.x + ImGui::GetWindowWidth(), from.y}, widgets::border(0.6f), 1);
    ImGui::Dummy({0, 3});
    ImGui::PopStyleVar();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 6);
    second_row(d, stage);
}

void DesignerPanel::frame_controls(DocumentView& v, float h) {
    const ResolutionPreset& now = resolution_of(v.frame_width, v.frame_height);
    const bool custom = now.width == 0;
    flow(170);
    ImGui::SetNextItemWidth(170);
    if (ImGui::BeginCombo("##res", custom ? std::format("{} x {}", v.frame_width, v.frame_height).c_str() : now.label.data())) {
        for (const ResolutionPreset& p : kResolutions) {
            if (ImGui::Selectable(std::format("{}   {}", p.label, p.note).c_str(), &p == &now) && p.width != 0) {
                v.frame_width = p.width, v.frame_height = p.height;
                v.fit_pending = true;
            }
        }
        ImGui::EndCombo();
    }
    widgets::tip("Frame size in device pixels: the window size the game would lay out into");
    if (custom) {
        for (const auto& [id, size] : {std::pair("##cw", &v.frame_width), std::pair("##ch", &v.frame_height)}) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(64);
            int typed = *size;
            if (ImGui::InputInt(id, &typed, 0)) *size = std::clamp(typed, 16, 16384);
        }
    }
    ImGui::SameLine();
    const auto swap = [](ImDrawList* dl, float x, float y, float s, ImU32 c) {
        glyphs::arrow(dl, x + s * 0.1f, y + s * 0.3f, x + s * 0.9f, y + s * 0.3f, c, 1.4f, s * 0.8f);
        glyphs::arrow(dl, x + s * 0.9f, y + s * 0.7f, x + s * 0.1f, y + s * 0.7f, c, 1.4f, s * 0.8f);
    };
    if (widgets::icon_button("##swap", h, swap, "Swap width and height (portrait)")) {
        std::swap(v.frame_width, v.frame_height);
        v.fit_pending = true;
    }
    flow(90);
    scale_combo("##uiscale", "UI ", v.ui_scale, kUiScales, "UI scale: the game's UI size setting (logical px x scale)");
    flow(90);
    scale_combo("##dpi", "DPI ", v.pixel_ratio, kPixelRatios, "Device pixel ratio: high-density displays draw more pixels per logical pixel");
}

void DesignerPanel::zoom_control(DocumentView& v) {
    CanvasTransform& t = v.transform;
    const auto percent = [](float zoom) { return std::to_string(whole(zoom * 100)) + "%"; };
    flow(80);
    ImGui::SetNextItemWidth(80);
    if (ImGui::BeginCombo("##zoom", percent(t.zoom()).c_str())) {
        if (ImGui::Selectable("Fit to Frame")) v.fit_pending = true;
        if (ImGui::Selectable("Frame Selection")) s_.frame_selection = true;
        ImGui::Separator();
        for (const float zoom : CanvasTransform::kStops) {
            if (!ImGui::Selectable(percent(zoom).c_str(), close_to(zoom, t.zoom()))) continue;
            // About the middle of the window in use, which is the list's.
            const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
            t.zoom_at(zoom, at.x + size.x / 2, at.y + size.y / 2);
        }
        ImGui::EndCombo();
    }
    widgets::tip("Editor zoom (view only; the authored UI scale is separate). Wheel zooms at the pointer.");
}

void DesignerPanel::overlay_controls(float h) {
    flow(h * 4 + 18);
    toggle("##ovBounds", h, [](ImDrawList* dl, float x, float y, float s, ImU32 c) { glyphs::dashed_rect(dl, x, y, x + s, y + s, c, 1); }, "Show element bounds", s_.show_bounds);
    ImGui::SameLine();
    toggle("##ovSpacing", h, [](ImDrawList* dl, float x, float y, float s, ImU32 c) {
        dl->AddRect({x, y}, {x + s, y + s}, c, 1, 1.f);
        dl->AddRect({x + s * 0.25f, y + s * 0.25f}, {x + s * 0.75f, y + s * 0.75f}, c, 1, 1.f);
    }, "Show margin and padding of the selection", s_.show_spacing);
    ImGui::SameLine();
    toggle("##ovFlex", h, [](ImDrawList* dl, float x, float y, float s, ImU32 c) { glyphs::direction(dl, "row", x, y, s, c); }, "Show flex flow and gaps of the selected container",
           s_.show_flex);
    ImGui::SameLine();
    toggle("##ovRulers", h, [](ImDrawList* dl, float x, float y, float s, ImU32 c) {
        dl->AddLine({x, y + s * 0.2f}, {x + s, y + s * 0.2f}, c, 1.5f);
        dl->AddLine({x + s * 0.2f, y}, {x + s * 0.2f, y + s}, c, 1.5f);
        for (int i = 1; i < 4; i++) {
            const float at = x + s * 0.2f + static_cast<float>(i) * s * 0.2f;
            dl->AddLine({at, y + s * 0.2f}, {at, y + s * 0.35f}, c, 1);
        }
    }, "Rulers", s_.show_rulers);
}

void DesignerPanel::snap_controls(float h) {
    flow(h * 2 + 70);
    toggle("##snapEdges", h, [](ImDrawList* dl, float x, float y, float s, ImU32 c) {
        dl->AddRect({x + s * 0.1f, y + s * 0.3f}, {x + s * 0.5f, y + s * 0.7f}, c, 1, 1.2f);
        dl->AddRect({x + s * 0.5f, y + s * 0.1f}, {x + s * 0.9f, y + s * 0.5f}, c, 1, 1.2f);
        dl->AddLine({x + s * 0.5f, y}, {x + s * 0.5f, y + s}, glyphs::rgba(0.95f, 0.25f, 0.65f, 1), 1.2f);
    }, "Snap to parent and sibling edges (hold Alt to bypass)", s_.snap_edges);
    ImGui::SameLine();
    toggle("##snapGrid", h, [](ImDrawList* dl, float x, float y, float s, ImU32 c) {
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) dl->AddCircleFilled({x + s * (0.2f + static_cast<float>(i) * 0.3f), y + s * (0.2f + static_cast<float>(j) * 0.3f)}, s * 0.06f, c);
        }
    }, "Snap to the grid", s_.snap_grid);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(60);
    if (ImGui::BeginCombo("##gridStep", (std::to_string(s_.grid_step) + " px").c_str())) {
        for (const int step : {1, 2, 4, 8, 10, 16, 20, 32, 50}) {
            if (ImGui::Selectable((std::to_string(step) + " px").c_str(), step == s_.grid_step)) s_.grid_step = step;
        }
        ImGui::EndCombo();
    }
}

void DesignerPanel::align_controls(float h) {
    struct Op {
        Align how;
        const char *name, *tip;  // the glyph's
    };
    constexpr Op ops[] = {{Align::left, "LEFT", "Align left edges"}, {Align::center_x, "CENTER_X", "Align horizontal centres"}, {Align::right, "RIGHT", "Align right edges"},
                          {Align::top, "TOP", "Align top edges"}, {Align::center_y, "CENTER_Y", "Align vertical centres"}, {Align::bottom, "BOTTOM", "Align bottom edges"},
                          {Align::distribute_x, "DISTRIBUTE_X", "Distribute horizontally (3+)"}, {Align::distribute_y, "DISTRIBUTE_Y", "Distribute vertically (3+)"}};
    const bool can = s_.can_align();
    flow(h * 8 + 7 * 2);
    for (const Op& op : ops) {
        const auto glyph = [&op](ImDrawList* dl, float x, float y, float s, ImU32 c) { glyphs::align_op(dl, op.name, x, y, s, c); };
        const std::string tip = std::string(op.tip) + "\nWorks on absolutely positioned elements; a single one aligns to its parent.";
        if (widgets::icon_button((std::string("##al") + op.name).c_str(), h, glyph, tip.c_str(), false, can)) s_.align(op.how);
        ImGui::SameLine(0, 2);
    }
}

void DesignerPanel::second_row(UiDocument& d, Stage& stage) {
    const std::string key = d.primary();
    if (stage.mode() == Stage::Mode::design) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("State");
        ImGui::SameLine();
        if (key.empty()) {
            ImGui::TextDisabled("(select an element to force :hover, :active ...)");
        } else {
            for (const std::string state : {"hover", "active", "focus", "checked", "disabled"}) {
                const bool on = stage.forced_states(key).contains(state);
                if (toggle_button((":" + state + "##fs" + state).c_str(), on)) stage.force_state(key, state, !on);
                ImGui::SameLine(0, 3);
            }
            if (!stage.all_forced_states().empty()) {
                if (ImGui::SmallButton("Clear##fsClear")) stage.clear_forced_states();
                ImGui::SameLine();
            }
        }
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, tone(Tone::warning));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Previewing: input goes to the document. Fixtures answer host actions.");
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::SmallButton("Restart")) {
            stage.set_mode(Stage::Mode::design);
            stage.set_mode(Stage::Mode::preview);
        }
    }
    constexpr float right = 2 * 110 + 30;
    const float edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - ImGui::GetWindowPos().x;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 8, edge - right));
    if (ImGui::Button("Graphs...", {90, 0})) ask_.graphs();
    widgets::tip("Behavior graphs of this document (compile to Lua on the same runtime)");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    if (ImGui::BeginCombo("##renderer", s_.gpu ? "GPU" : "CPU raster")) {
        if (ImGui::Selectable("GPU framebuffer", s_.gpu)) s_.gpu = true;
        if (ImGui::Selectable("CPU raster", !s_.gpu)) s_.gpu = false;
        ImGui::EndCombo();
    }
    widgets::tip("Both paint with the game's Masonry code; the raster path avoids GPU flicker in pop-out windows");
    ImGui::Dummy({0, 2});
}

}  // namespace mason::editor::uiwork
