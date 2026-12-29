#include "app/uidoc/details_layout.hpp"

#include "app/uidoc/glyphs.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::uiwork {

namespace {

int rounded(float v) { return static_cast<int>(std::floor(static_cast<double>(v) + 0.5)); }

// --- Position -----------------------------------------------------------------------------------------------

// The parent's box with the element in it, and the sides it is pinned to lit.
void draw_pins(const DetailsTarget& t) {
    constexpr float kSize = 64;
    const ImVec2 cursor = ImGui::GetCursorScreenPos(), at{cursor.x + DetailRows::label_width(), cursor.y + 2}, end{at.x + kSize * 1.6f, at.y + kSize};
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    dl->AddRect(at, end, widgets::border(1), 3.f, 0, 1.f);
    const ImVec2 box{at.x + kSize * 0.5f, at.y + kSize * 0.3f}, box_end{at.x + kSize * 1.1f, at.y + kSize * 0.7f};
    dl->AddRectFilled(box, box_end, widgets::accent(0.35f), 2);
    dl->AddRect(box, box_end, widgets::accent(1), 2.f, 0, 1.f);
    const auto pin = [&](const char* side, ImVec2 from, ImVec2 to) {
        const fields::Maybe v = t.effective(side);
        const bool set = v && !(v->string() != nullptr && *v->string() == "auto");
        const ImU32 color = set ? glyphs::rgba(0.30f, 0.78f, 0.86f, 1) : widgets::dim(0.45f);
        glyphs::dashed(dl, from.x, from.y, to.x, to.y, color, 1.5f, 3, 2);
        dl->AddCircleFilled(from, 2.5f, color);
    };
    const float cx = (box.x + box_end.x) / 2, cy = (box.y + box_end.y) / 2;
    pin("left", {at.x, cy}, {box.x, cy});
    pin("right", {box_end.x, cy}, {end.x, cy});
    pin("top", {cx, at.y}, {cx, box.y});
    pin("bottom", {cx, box_end.y}, {cx, end.y});
    ImGui::Dummy({0, kSize + 6});
}

void draw_position(Shared& s, DetailRows& rows) {
    if (!rows.visible("Position", "position")) return;
    const DetailsTarget& t = rows.target();
    const bool set = t.style("position").set(), absolute = t.keyword("position", "relative") == "absolute";
    rows.begin("Position", "position\nRelative: placed by the parent's flex layout.\nAbsolute: placed by left/top/right/bottom inside the parent.", set, t.bound("style:position"));
    const int clicked = widgets::segmented_text("pos", absolute ? 1 : 0, {"Relative", "Absolute"}, ImGui::GetFrameHeight());
    if (clicked >= 0 && (clicked == 1) != absolute) {
        Declarations d{{"position", ui::Value(absolute ? "relative" : "absolute")}};
        if (!absolute && t.element && !t.internal()) {  // it stays where it is
            const ImVec2 at = s.offsets(t.keys.front());
            d.push_back({"left", ui::Value(rounded(at.x))});
            d.push_back({"top", ui::Value(rounded(at.y))});
        }
        s.run(t.set_style(d, absolute ? "Make relative" : "Make absolute"));
        s.end_interaction();
    }
    if (rows.end(set, "position")) s.run(t.set_style("position", std::nullopt));
    if (!absolute) return;
    draw_pins(t);
    rows.length("Left", "left", true);
    rows.length("Top", "top", true);
    rows.length("Right", "right", true);
    rows.length("Bottom", "bottom", true);
    rows.number("Layer", "-sb-layer", 0.1f, -1000, 1000, true);
}

// --- Margin and padding -------------------------------------------------------------------------------------

void draw_side(Shared& s, const DetailsTarget& t, const std::string& property, float x, float y, float width) {
    ImGui::SetCursorScreenPos({x, y});
    const fields::Authored authored = t.style(property);
    const fields::Maybe effective = t.effective(property);
    const fields::Result r = fields::number("bm_" + property, authored, effective ? effective : ui::Value(0), 0.5f, -10000, 10000, true, width);
    if (r.changed) s.run(t.set_style(property, r.value));
    if (r.ended) s.end_interaction();
    widgets::tip(property + (authored.set() ? "  (authored; right-click to reset)" : "  from " + t.origin(property)));
    if (!authored.set()) return;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) s.run(t.set_style(property, std::nullopt));
    const float line = y + ImGui::GetFrameHeight() - 2;
    ImGui::GetWindowDrawList()->AddLine({x + 3, line}, {x + width - 3, line}, t.internal() ? glyphs::type_color(kInstance, 1) : widgets::accent(1), 2);
}

// One box in the other with a field on each side, as the tools of browsers show them.
void draw_boxes(Shared& s, const DetailRows& rows) {
    if (!rows.visible("Margin Padding", "margin")) return;
    const DetailsTarget& t = rows.target();
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, field = ImGui::GetFrameHeight(), h = field * 6.4f, margin = field * 1.1f, padding = field * 1.2f, inner = margin + padding;
    const ImU32 margin_color = glyphs::rgba(0.96f, 0.62f, 0.26f, 0.16f), padding_color = glyphs::rgba(0.40f, 0.80f, 0.45f, 0.18f);
    const auto box = [&](float inset) { return std::pair(ImVec2{at.x + inset, at.y + inset}, ImVec2{at.x + w - inset, at.y + h - inset}); };
    const auto [outer, outer_end] = box(0);
    dl->AddRectFilled(outer, outer_end, margin_color, 4);
    dl->AddRect(outer, outer_end, glyphs::with_alpha(margin_color, 1), 4.f, 0, 1.f);
    const auto [middle, middle_end] = box(margin);
    dl->AddRectFilled(middle, middle_end, padding_color, 3);
    dl->AddRect(middle, middle_end, glyphs::with_alpha(padding_color, 1), 3.f, 0, 1.f);
    const auto [content, content_end] = box(inner);
    dl->AddRectFilled(content, content_end, widgets::frame(1), 2);
    dl->AddText({outer.x + 4, outer.y + 2}, widgets::dim(1), "margin");
    dl->AddText({middle.x + 4, middle.y + 2}, widgets::dim(1), "padding");
    if (t.element) {
        const ui::Rect r = t.element.rect();
        const float scale = std::max(0.01f, s.view()->scale());
        const std::string size = std::to_string(rounded(r.width / scale)) + " x " + std::to_string(rounded(r.height / scale));
        dl->AddText({at.x + (w - ImGui::CalcTextSize(size.c_str()).x) / 2, at.y + h / 2 - ImGui::GetTextLineHeight() / 2}, widgets::text(0.8f), size.c_str());
    }
    const float fw = std::min(44.f, w / 7), cx = at.x + w / 2 - fw / 2, cy = at.y + h / 2 - field / 2;
    draw_side(s, t, "margin-top", cx, at.y + (margin - field) / 2, fw);
    draw_side(s, t, "margin-bottom", cx, at.y + h - margin + (margin - field) / 2, fw);
    draw_side(s, t, "margin-left", at.x + (margin - fw) / 2 + 1, cy, fw);
    draw_side(s, t, "margin-right", at.x + w - margin + (margin - fw) / 2 - 1, cy, fw);
    draw_side(s, t, "padding-top", cx, at.y + margin + (padding - field) / 2, fw);
    draw_side(s, t, "padding-bottom", cx, at.y + h - inner + (padding - field) / 2, fw);
    draw_side(s, t, "padding-left", at.x + margin + (padding - fw) / 2, cy, fw);
    draw_side(s, t, "padding-right", at.x + w - inner + (padding - fw) / 2, cy, fw);
    ImGui::SetCursorScreenPos({at.x, at.y + h + 4});
    ImGui::Dummy({w, 0});
}

}  // namespace

void draw_layout(Shared& s, DetailRows& rows) {
    const DetailsTarget& t = rows.target();
    draw_position(s, rows);
    widgets::caption("Size");
    rows.length("Width", "width", true);
    rows.length("Height", "height", true);
    if (rows.visible("Min / Max", "min-width")) {
        rows.length("Min Width", "min-width", true);
        rows.length("Max Width", "max-width", true);
        rows.length("Min Height", "min-height", true);
        rows.length("Max Height", "max-height", true);
    }
    rows.number("Aspect Ratio", "aspect-ratio", 0.01f, 0, 100, false);

    const auto direction = [](const char* word) -> widgets::Glyph { return [word](ImDrawList* dl, float x, float y, float size, ImU32 c) { glyphs::direction(dl, word, x, y, size, c); }; };
    const auto justify = [](const char* word, bool row) -> widgets::Glyph { return [word, row](ImDrawList* dl, float x, float y, float size, ImU32 c) { glyphs::justify(dl, word, row, x, y, size, c); }; };
    const auto align = [](const char* word, bool row) -> widgets::Glyph { return [word, row](ImDrawList* dl, float x, float y, float size, ImU32 c) { glyphs::align(dl, word, row, x, y, size, c); }; };
    if (t.internal() ? t.element && !t.element.children().empty() : accepts_children(t.type())) {
        widgets::caption("Flex Container");
        const bool row = t.keyword("flex-direction", "column").starts_with("row");
        rows.segmented("Direction", "flex-direction", {"row", "column", "row-reverse", "column-reverse"},
                       {direction("row"), direction("column"), direction("row-reverse"), direction("column-reverse")},
                       {"Row (left to right)", "Column (top to bottom)", "Row reversed", "Column reversed"});
        rows.segmented("Justify", "justify-content", {"flex-start", "center", "flex-end", "space-between", "space-around", "space-evenly"},
                       {justify("flex-start", row), justify("center", row), justify("flex-end", row), justify("space-between", row), justify("space-around", row), justify("space-evenly", row)},
                       {"Start", "Center", "End", "Space between", "Space around", "Space evenly"});
        rows.segmented("Align Items", "align-items", {"flex-start", "center", "flex-end", "stretch", "baseline"},
                       {align("flex-start", row), align("center", row), align("flex-end", row), align("stretch", row), align("baseline", row)},
                       {"Start", "Center", "End", "Stretch", "Baseline"});
        rows.keyword("Wrap", "flex-wrap");
        if (t.keyword("flex-wrap", "nowrap") != "nowrap") rows.keyword("Align Content", "align-content");
        rows.length("Row Gap", "row-gap", false);
        rows.length("Column Gap", "column-gap", false);
    }
    if (const Element parent = t.element ? t.element.parent() : Element()) {
        widgets::caption("Flex Item");
        const bool row = parent.style().keyword("flex-direction", "column").starts_with("row");
        const widgets::Glyph letter = [](ImDrawList* dl, float x, float y, float size, ImU32 c) { dl->AddText({x + size * 0.05f, y + size * 0.05f}, c, "A"); };
        rows.segmented("Align Self", "align-self", {"auto", "flex-start", "center", "flex-end", "stretch"},
                       {letter, align("flex-start", row), align("center", row), align("flex-end", row), align("stretch", row)},
                       {"Auto (from the container)", "Start", "Center", "End", "Stretch"});
        rows.number("Grow", "flex-grow", 0.05f, 0, 1000, false);
        rows.number("Shrink", "flex-shrink", 0.05f, 0, 1000, false);
        rows.length("Basis", "flex-basis", true);
    }
    widgets::caption("Spacing");
    draw_boxes(s, rows);
    rows.length("Translate X", "translate-x", false);
    rows.length("Translate Y", "translate-y", false);
}

}  // namespace mason::editor::uiwork
