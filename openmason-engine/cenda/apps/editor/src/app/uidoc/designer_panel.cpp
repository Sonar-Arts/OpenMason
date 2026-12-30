#include "app/uidoc/designer_panel.hpp"

#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "core/files.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace mason::editor::uiwork {

void DesignerPanel::draw(float seconds) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    const bool open = ImGui::Begin(kTitle, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    s_.designer_focused = open && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (open) {
        tabs();
        if (UiDocument* const d = s_.doc()) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 6);
            toolbar(*d);
            banner(*d);
            const float below = ImGui::GetTextLineHeight() + 8;
            const ImVec2 room = ImGui::GetContentRegionAvail();
            s_.stage()->hide(s_.view()->hidden);
            canvas_.draw(room.x, std::max(60.f, room.y - below), s_.designer_focused, seconds);
            status(*d, room.x, below);
        } else {
            welcome();
        }
    } else {
        canvas_.let_go();
    }
    ImGui::End();
}

// --- Tabs -----------------------------------------------------------------------------------------------------

void DesignerPanel::tabs() {
    const std::vector<UiDocumentPtr> open = s_.documents.all();
    if (open.empty()) return;
    // Another document came to the front from outside: the bar follows. Else the documents follow the bar.
    const UiDocument* const front = s_.doc();
    const bool lead = front != shown_tab_;
    std::vector<UiDocumentPtr> closing;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {10, 5});
    {
        const RightClickGuard guard;
        if (ImGui::BeginTabBar("##uiDocTabs", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_AutoSelectNewTabs)) {
            for (const UiDocumentPtr& d : open) {
                bool keep = true;
                const ImGuiTabItemFlags flags = (d->unsaved() ? ImGuiTabItemFlags_UnsavedDocument : 0) | (lead && d.get() == front ? ImGuiTabItemFlags_SetSelected : 0);
                const std::string id = std::format("{}", static_cast<const void*>(d.get()));
                const bool selected = ImGui::BeginTabItem((d->title() + "###uidoc" + id).c_str(), &keep, flags);
                if (ImGui::IsItemHovered()) {
                    const std::string from = d->origin() == UiDocument::Origin::sbui_copy ? "\nEditable copy of " + to_utf8(d->imported_from().filename()) : "";
                    widgets::tip((d->path().empty() ? "Not saved yet" : shown_path(s_, d->path())) + from + "\n" + d->id());
                }
                const std::string menu = "##tabctx" + id;
                guard.menu(menu.c_str());
                if (ImGui::BeginPopup(menu.c_str())) {
                    if (ImGui::MenuItem("Close")) closing.push_back(d);
                    if (ImGui::MenuItem("Close Others")) std::ranges::copy_if(open, std::back_inserter(closing), [&](const UiDocumentPtr& o) { return o != d; });
                    if (!d->path().empty() && ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(to_utf8(d->path()).c_str());
                    ImGui::EndPopup();
                }
                if (selected) {
                    if (!lead && d.get() != s_.doc()) s_.documents.activate(d.get());
                    ImGui::EndTabItem();
                }
                if (!keep) closing.push_back(d);
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::PopStyleVar();
    if (!closing.empty()) ask_.close(closing);
    shown_tab_ = s_.doc();
}

// --- Around the canvas -----------------------------------------------------------------------------------------

void DesignerPanel::offer_recovery(const UiDocumentPtr& d, const Recovery::Slot& slot) {
    std::erase_if(recovered_, [&](const auto& r) { return r.first.expired() || r.first.lock() == d; });
    recovered_.emplace_back(d, slot);
}

void DesignerPanel::banner(UiDocument& d) {
    const auto it = std::ranges::find_if(recovered_, [&](const auto& r) { return r.first.lock().get() == &d; });
    if (it == recovered_.end()) return;
    const Recovery::Slot slot = it->second;
    ImDrawList& dl = *ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, h = ImGui::GetFrameHeight() + 10;
    const ImVec4 under = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg), warning = tone(Tone::warning);
    const auto mixed = [](float a, float b) { return a + (b - a) * 0.22f; };
    dl.AddRectFilled(at, {at.x + w, at.y + h}, glyphs::rgba(mixed(under.x, warning.x), mixed(under.y, warning.y), mixed(under.z, warning.z), 1));
    glyphs::warning(&dl, at.x + 8, at.y + 6, h - 12, glyphs::rgba(warning.x, warning.y, warning.z, 1));
    ImGui::SetCursorScreenPos({at.x + h, at.y + 5});
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(("Unsaved changes from " + date_and_time(slot.saved_at) + " were recovered after Open Mason closed unexpectedly.").c_str());
    ImGui::SameLine();
    const bool restore = ImGui::Button("Restore");
    ImGui::SameLine();
    const bool discard = ImGui::Button("Discard");
    if (restore) s_.documents.restore(d, slot);
    if (discard) s_.documents.recovery().clear(slot);
    if (restore || discard) recovered_.erase(it);
    ImGui::SetCursorScreenPos({at.x, at.y + h});
    ImGui::Dummy({w, 0});
}

void DesignerPanel::status(UiDocument& d, float width, float height) {
    ImDrawList& dl = *ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    dl.AddRectFilled(at, {at.x + width, at.y + height}, widgets::color(ImGuiCol_MenuBarBg, 1));
    dl.AddLine(at, {at.x + width, at.y}, widgets::border(0.8f), 1);
    const auto toned = [](Tone t) { return ImGui::ColorConvertFloat4ToU32(tone(t)); };
    const std::string& m = d.message;
    const bool bad = m.starts_with("Cannot") || m.starts_with("No ") || m.contains("cannot") || m.starts_with("Not saved") || m.contains("refused") || m.contains("failed");
    dl.AddText({at.x + 8, at.y + 4}, bad ? toned(Tone::error) : widgets::dim(1), (m.empty() ? summary(d) : m).c_str());
    std::string right;
    if (const std::optional<ImVec2> p = canvas_.pointer()) right = std::format("{}, {}    ", whole(p->x), whole(p->y));
    const int errors = ask_.errors();
    if (errors > 0) right += std::format("{}{}    ", errors, errors == 1 ? " problem" : " problems");
    right += d.unsaved() ? "unsaved" : "saved";
    dl.AddText({at.x + width - ImGui::CalcTextSize(right.c_str()).x - 10, at.y + 4}, errors > 0 ? toned(Tone::warning) : widgets::dim(1), right.c_str());
    ImGui::Dummy({width, height});
}

std::string DesignerPanel::summary(UiDocument& d) {
    if (s_.stage()->mode() == Stage::Mode::preview) return "Preview: the document receives pointer, wheel and (while focused) keys. Middle drag pans, Ctrl+wheel zooms.";
    if (d.selection().empty()) return "Click to select, drag to move, handles resize, wheel zooms, middle/right drag pans. Double-click drills into components.";
    if (d.selection().size() > 1) return std::to_string(d.selection().size()) + " elements selected";
    const Element el = s_.element(d.primary());
    if (!el) return d.primary();
    const float scale = s_.view()->scale();
    const ui::Rect r = el.rect();
    return std::format("{} {}   {} x {}  at {}, {}", el.type(), el.name().empty() ? el.key() : "#" + el.name(), whole(r.width / scale), whole(r.height / scale), whole(r.x / scale),
                       whole(r.y / scale));
}

// --- Without a document ----------------------------------------------------------------------------------------

void DesignerPanel::welcome() {
    const ImVec2 room = ImGui::GetContentRegionAvail(), corner = ImGui::GetCursorScreenPos();
    const float card = std::min(520.f, room.x - 40);
    const ImVec2 at{corner.x + (room.x - card) / 2, corner.y + std::max(30.f, room.y * 0.18f)};
    glyphs::widget(ImGui::GetWindowDrawList(), "Button", at.x + card / 2 - 28, at.y, 56, widgets::accent(0.9f));
    const char* const title = "UI Editor";
    ImGui::SetCursorScreenPos({at.x + (card - ImGui::CalcTextSize(title).x) / 2, at.y + 70});
    ImGui::TextUnformatted(title);
    const std::string& game = s_.project.game().name;
    const std::string about = "Build " + (game.empty() ? "" : game + " ") + "screens and components: flexbox layout, style sheets, bindings and Lua.";
    ImGui::SetCursorScreenPos({at.x + std::max(0.f, (card - ImGui::CalcTextSize(about.c_str()).x) / 2), at.y + 92});
    widgets::dim_text(about);
    ImGui::SetCursorScreenPos({at.x, at.y + 126});
    const ImVec2 button{(card - 16) / 3, 32};
    if (primary_button("New Screen", button)) ask_.create(Template::menu_screen);
    ImGui::SameLine(0, 8);
    if (ImGui::Button("New Component", button)) ask_.create(Template::button_component);
    ImGui::SameLine(0, 8);
    if (ImGui::Button("Open...", button)) ask_.open();

    using Kind = ProjectContext::Entry::Kind;
    int listed = 0;
    std::optional<fs::path> chosen;
    for (const ProjectContext::Entry& e : s_.project.entries()) {
        if ((e.kind != Kind::screen && e.kind != Kind::component) || listed == 8) continue;
        if (listed++ == 0) {
            ImGui::SetCursorScreenPos({at.x, at.y + 176});
            widgets::dim_text("In this project");
        }
        ImGui::SetCursorScreenPos({at.x, ImGui::GetCursorScreenPos().y});
        if (ImGui::Selectable((e.label() + "   " + e.relative + "##welcome" + to_utf8(e.path)).c_str(), false, 0, {card, 0})) chosen = e.path;
    }
    if (chosen) ask_.open_file(*chosen);
}

}  // namespace mason::editor::uiwork
