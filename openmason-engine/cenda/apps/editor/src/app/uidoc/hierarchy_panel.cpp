#include "app/uidoc/hierarchy_panel.hpp"

#include "app/cards.hpp"
#include "app/uidoc/context_menus.hpp"
#include "app/uidoc/drag_payloads.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "uidoc/node_commands.hpp"
#include "uidoc/palette.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

namespace {
using Kind = HierarchyRow::Kind;

void toggle(Names& names, const std::string& key) {
    if (names.erase(key) == 0) names.insert(key);
}
}  // namespace

void HierarchyPanel::draw() {
    if (!ImGui::Begin(kTitle)) return ImGui::End();
    s_.note_focus();
    UiDocument* const doc = s_.doc();
    if (doc == nullptr) {
        widgets::empty_state("No document", "Open or create a UI document to see its elements.");
        return ImGui::End();
    }
    // The field gets the keyboard only after the window that was asked for in front, which would take it away again.
    if (!s_.rename.empty() && s_.focus.empty()) start_rename(std::exchange(s_.rename, {}));
    if (doc->selection() != last_selection_) {
        last_selection_ = doc->selection();
        scroll_to_selection_ = true;
        reveal_selection(*doc, *s_.view());
    }
    widgets::search_field("##hierSearch", search_, "Search elements");
    ImGui::Spacing();
    const Rows rows = hierarchy(*doc, *s_.view(), s_.screen(), widgets::query_of(search_));
    const auto troubled = troubled_elements(s_.screen());
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {ImGui::GetStyle().ItemSpacing.x, 0});
    if (ImGui::BeginChild("##hierRows")) {
        for (const HierarchyRow& r : rows) row(r, rows, troubled);
        const float w = ImGui::GetContentRegionAvail().x;
        ImGui::Dummy({w, std::max(points(40), ImGui::GetContentRegionAvail().y)});  // room to drop something behind everything else
        if (ImGui::BeginDragDropTarget()) {
            accept_drop(end_of(doc->root().id));
            ImGui::EndDragDropTarget();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if (focused && !ImGui::GetIO().WantTextInput && renaming_.empty()) keys(rows);
    scroll_to_selection_ = false;
    ImGui::End();
}

void HierarchyPanel::row(const HierarchyRow& r, const Rows& rows, const std::map<std::string, ui::Diagnostic::Severity>& troubled) {
    UiDocument& doc = *s_.doc();
    DocumentView& view = *s_.view();
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float line = ImGui::GetTextLineHeight(), h = line + points(8), w = ImGui::GetContentRegionAvail().x, pad = points(4), step = points(14);
    const ImVec2 at = ImGui::GetCursorScreenPos(), end{at.x + w, at.y + h};
    const float inset = at.x + pad + static_cast<float>(r.depth) * step;
    const bool selected = r.kind != Kind::slot && doc.selected(r.key);

    ImGui::PushID(r.key.c_str());
    ImGui::InvisibleButton("##row", {w, h});
    const bool hovered = ImGui::IsItemHovered();
    if (hovered && r.kind != Kind::slot) s_.hover(r.key);
    if (scroll_to_selection_ && selected && r.key == doc.primary()) ImGui::SetScrollHereY(0.5f);

    if (selected) dl->AddRectFilled(at, end, widgets::accent(ImGui::IsWindowFocused() ? 0.42f : 0.26f), points(3));
    else if (hovered || r.key == s_.hovered) dl->AddRectFilled(at, end, widgets::accent(0.12f), points(3));
    for (int i = 1; i <= r.depth; i++) {
        const float x = at.x + pad + static_cast<float>(i) * step - step / 2;
        dl->AddLine({x, at.y}, {x, end.y}, widgets::border(0.35f), points(1));
    }
    const float arrow = h * 0.55f;
    if (r.expandable) {
        const bool over = ImGui::IsMouseHoveringRect({inset, at.y}, {inset + arrow + points(2), end.y});
        glyphs::chevron(dl, inset, at.y + (h - arrow) / 2, arrow, over ? widgets::text(1) : widgets::dim(1), r.expanded);
        if (over && ImGui::IsItemClicked()) {
            toggle(view.collapsed, r.key);
            return ImGui::PopID();
        }
    }
    const float gx = inset + arrow + points(2), gs = h - points(8);
    const bool dimmed = r.kind == Kind::inner || view.hidden.contains(r.key);
    if (r.kind == Kind::slot) {
        glyphs::dashed_rect(dl, gx + points(1), at.y + points(5), gx + gs - points(1), end.y - points(5), glyphs::type_color(kInstance, 0.8f), points(1));
    } else {
        glyphs::widget(dl, r.type, gx, at.y + pad, gs, glyphs::type_color(r.type, dimmed ? 0.55f : 1));
    }
    name(r, {gx + gs + points(6), at.y + (h - line) / 2}, at.x, w, dimmed);

    const auto trouble = troubled.find(r.key);
    if (r.kind != Kind::slot && marks(r, at, w, h, hovered, trouble == troubled.end() ? std::nullopt : std::optional(trouble->second))) return ImGui::PopID();

    if (ImGui::IsItemClicked() && renaming_.empty()) click(r, rows);
    if (hovered && ImGui::IsMouseDoubleClicked(0) && r.kind == Kind::node) start_rename(r.key);
    if (ImGui::IsItemClicked(1) && r.kind != Kind::slot && !doc.selected(r.key)) doc.select({r.key});
    if (r.kind != Kind::slot && ImGui::BeginPopupContextItem("##rowMenu")) {
        row_menu(r);
        ImGui::EndPopup();
    }
    drag(r, at, w, h, inset);
    ImGui::PopID();
}

// Its name and what it is, or the field to rename it.
void HierarchyPanel::name(const HierarchyRow& r, ImVec2 at, float row_x, float w, bool dimmed) {
    if (r.key != renaming_) {
        ImDrawList* const dl = ImGui::GetWindowDrawList();
        const std::string label = r.kind == Kind::slot ? "slot  " + r.label : r.label;
        dl->AddText(at, r.kind == Kind::slot ? glyphs::type_color(kInstance, 1) : dimmed ? widgets::dim(1) : widgets::text(1), label.c_str());
        dl->AddText({at.x + ImGui::CalcTextSize(label.c_str()).x + points(8), at.y}, widgets::dim(0.85f), r.detail.c_str());
        return;
    }
    ImGui::SetCursorScreenPos({at.x, ImGui::GetItemRectMin().y + points(2)});
    ImGui::SetNextItemWidth(std::max(points(80), w - (at.x - row_x) - points(60)));
    if (std::exchange(rename_focus_, false)) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##rename", &typed_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (enter || (ImGui::IsItemDeactivated() && !escape)) s_.run(rename_node(std::exchange(renaming_, {}), typed_));
    else if (escape) renaming_.clear();
}

// At the right end, from there to the left: lock and eye while the mouse is on it or one of them is used, then what there is to know of it.
bool HierarchyPanel::marks(const HierarchyRow& r, ImVec2 at, float w, float h, bool hovered, std::optional<ui::Diagnostic::Severity> trouble) {
    DocumentView& view = *s_.view();
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float s = h - points(10), y = at.y + points(5), around = points(2), next = s + points(6);
    float x = at.x + w - points(4);
    const bool hidden = view.hidden.contains(r.key), locked = view.locked.contains(r.key);
    const auto over = [&] { return ImGui::IsMouseHoveringRect({x - around, at.y}, {x + s + around, at.y + h}); };
    if (hovered || hidden || locked) {
        x -= s + points(4);
        const bool over_lock = over();
        glyphs::lock(dl, x, y, s, over_lock ? widgets::text(1) : widgets::dim(1), locked);
        if (over_lock && ImGui::IsItemClicked()) {
            toggle(view.locked, r.key);
            return true;
        }
        if (over_lock) ImGui::SetTooltip("%s", locked ? "Unlock (canvas can select it)" : "Lock (canvas clicks pass through)");
        x -= next;
        const bool over_eye = over();
        glyphs::eye(dl, x, y, s, over_eye ? widgets::text(1) : widgets::dim(1), !hidden);
        if (over_eye && ImGui::IsItemClicked()) {
            toggle_hidden(s_, r.key);
            return true;
        }
        if (over_eye) ImGui::SetTooltip("Designer visibility only; the document is not changed");
    }
    if (const ui::Node* const n = r.kind == Kind::node ? s_.node(r.key) : nullptr; n != nullptr && !n->bindings.empty()) {
        x -= next;
        glyphs::link(dl, x, y, s, glyphs::rgba(0.40f, 0.72f, 0.95f, 1));
    }
    if (r.kind == Kind::inner && is_overridden(*s_.doc(), r.key)) {
        x -= next;
        dl->AddCircleFilled({x + s / 2, at.y + h / 2}, s * 0.3f, widgets::accent(1));
    }
    if (trouble) {
        x -= next;
        const bool error = *trouble == ui::Diagnostic::Severity::kError;
        (error ? glyphs::error : glyphs::warning)(dl, x, y, s, ImGui::ColorConvertFloat4ToU32(tone(error ? Tone::error : Tone::warning)));
    }
    return false;
}

void HierarchyPanel::row_menu(const HierarchyRow& r) {
    DocumentView& view = *s_.view();
    if (const ui::Node* const n = r.kind == Kind::node ? s_.node(r.key) : nullptr; n != nullptr && n->instance) {
        if (ImGui::MenuItem(view.show_internals.contains(r.key) ? "Hide Component Internals" : "Show Component Internals") && view.show_internals.erase(r.key) == 0) {
            view.show_internals.insert(r.key);
            view.collapsed.erase(r.key);
        }
        ImGui::Separator();
    }
    element_menu(s_);
}

void HierarchyPanel::drag(const HierarchyRow& r, ImVec2 at, float w, float h, float inset) {
    UiDocument& doc = *s_.doc();
    if (r.kind == Kind::node && r.key != doc.root().id && ImGui::BeginDragDropSource()) {
        if (!doc.selected(r.key)) doc.select({r.key});
        set_drag_text(kNodePayload, r.key);
        const std::size_t n = document_nodes(doc.selection()).size();
        ImGui::TextUnformatted((n > 1 ? std::to_string(n) + " elements" : r.label).c_str());
        ImGui::EndDragDropSource();
    }
    if (r.kind == Kind::inner || !ImGui::BeginDragDropTarget()) return;
    if (const std::optional<Place> to = drop_place(doc, r, (ImGui::GetMousePos().y - at.y) / h)) {
        ImDrawList* const dl = ImGui::GetWindowDrawList();
        const ImU32 accent = widgets::accent(1);
        if (to->index == kLast) {
            dl->AddRect({at.x + points(1), at.y + points(1)}, {at.x + w - points(1), at.y + h - points(1)}, accent, points(3), 0, points(2));
        } else {
            const std::optional<Place> own = locate(doc.root(), r.key);
            const float y = own && own->index == to->index ? at.y : at.y + h;
            dl->AddLine({inset, y}, {at.x + w - points(4), y}, accent, points(2.5f));
            dl->AddCircleFilled({inset, y}, points(3.5f), accent);
        }
        accept_drop(*to);
    }
    ImGui::EndDragDropTarget();
}

void HierarchyPanel::accept_drop(const Place& at) {
    if (accept_drag_text(kNodePayload, ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) s_.run(move_nodes(document_nodes(s_.doc()->selection()), at));
    if (const std::optional<Dropped> item = accept_drag_text(kPalettePayload, ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
        s_.run(place_palette_item(item->text, s_.project, at));
    }
}

void HierarchyPanel::click(const HierarchyRow& r, const Rows& rows) {
    UiDocument& doc = *s_.doc();
    if (r.kind == Kind::slot) return doc.select({r.instance});
    if (ImGui::GetIO().KeyShift && !anchor_.empty()) return doc.select(row_range(rows, anchor_, r.key));
    anchor_ = r.key;
    if (ImGui::GetIO().KeyCtrl) doc.toggle(r.key);
    else doc.select({r.key});
}

void HierarchyPanel::start_rename(const std::string& key) {
    const ui::Node* const n = find(s_.doc()->root(), key);
    if (n == nullptr) return;
    renaming_ = key;
    typed_ = n->name.empty() ? n->id : n->name;
    rename_focus_ = true;
}

void HierarchyPanel::keys(const Rows& rows) {
    UiDocument& doc = *s_.doc();
    DocumentView& view = *s_.view();
    std::vector<const HierarchyRow*> elements;
    for (const HierarchyRow& r : rows) {
        if (r.kind != Kind::slot) elements.push_back(&r);
    }
    const std::string chosen = doc.primary();
    int at = -1;
    for (std::size_t i = 0; i < elements.size(); i++) {
        if (elements[i]->key == chosen) at = static_cast<int>(i);
    }
    const auto element = [&](int i) -> const HierarchyRow& { return *elements[static_cast<std::size_t>(i)]; };
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && at + 1 < static_cast<int>(elements.size())) {
        doc.select({element(at + 1).key});
    } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && at > 0) {
        doc.select({element(at - 1).key});
    } else if (at >= 0 && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
        if (const HierarchyRow& r = element(at); r.expandable && r.expanded) view.collapsed.insert(r.key);
        else s_.select_parent();
    } else if (at >= 0 && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
        view.collapsed.erase(element(at).key);
    } else if (!chosen.empty() && ImGui::IsKeyPressed(ImGuiKey_F2)) {
        start_rename(chosen);
    }
}

}  // namespace mason::editor::uiwork
