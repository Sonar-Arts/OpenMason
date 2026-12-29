#include "app/workspaces.hpp"

#include "app/java_layout.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace mason::editor {

namespace {
bool holds_window(const ImGuiDockNode* n) {
    if (!n) return false;
    return n->IsLeafNode() ? !n->Windows.empty() : holds_window(n->ChildNodes[0]) || holds_window(n->ChildNodes[1]);
}
}  // namespace

ImGuiID Workspaces::dock_space_id(std::string_view workspace) {
    return ImHashStr(("mason.workspace." + std::string(workspace)).c_str());
}

void Workspaces::show_first(ImGuiID node, const char* panel) {
    if (ImGuiDockNode* n = ImGui::DockBuilderGetNode(node)) n->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr(panel));
}

void Workspaces::dock_tabs(ImGuiID node, std::span<const char* const> panels) {
    short order = 0;
    for (const char* panel : panels) {
        ImGui::DockBuilderDockWindow(panel, node);
        // A window that was never drawn only has settings yet.
        if (ImGuiWindow* w = ImGui::FindWindowByName(panel)) w->DockOrder = order;
        else if (ImGuiWindowSettings* s = ImGui::FindWindowSettingsByID(ImHashStr(panel))) s->DockOrder = order;
        ++order;
    }
}

void Workspaces::open(std::string_view id) {
    if (!registry_.find(id)) return;
    open_.insert(std::string(id));
    if (detached_.contains(std::string(id))) {
        raise_ = id;
        return;
    }
    active_ = select_ = id;
}

void Workspaces::close(std::string_view id) {
    open_.erase(std::string(id));
    detached_.erase(std::string(id));
    if (active_ == id) active_.clear();
    if (focused_ == id) focused_.clear();
}

bool Workspaces::can_detach(std::string_view id) const {
    return is_open(id) && !is_detached(id) && std::ranges::count_if(open_, [&](const std::string& o) { return !detached_.contains(o); }) > 1;
}

void Workspaces::detach(std::string_view id) {
    if (can_detach(id)) detached_.insert(std::string(id));
}

void Workspaces::dock_back(std::string_view id) {
    if (detached_.erase(std::string(id)) > 0) select_ = id;
}

void Workspaces::ask_to_close(std::string_view id) {
    const WorkspaceInfo* w = registry_.find(id);
    if (!w || !is_open(id)) return;
    if (before_close) before_close(*w, [this, id = std::string(id)] { close(id); });
    else close(id);
}

WorkspaceInfo* Workspaces::opener_of(std::string_view file_type) {
    const FileOpener* o = openers_.find(file_type);
    return o ? registry_.find(o->workspace) : nullptr;
}

void Workspaces::save_session(ProjectFile& project) const {
    const auto recorded = project.session();
    SessionState s = recorded.value_or(SessionState{});
    const WorkspaceInfo* front = registry_.find(active_);
    if (front && !front->session.empty() && active_ != restored_front_) s.workspace = front->session;
    for (const WorkspaceInfo* w : registry_.all()) {
        if (w->session.empty()) continue;
        const auto it = std::ranges::find(s.detached, w->session);
        const bool own = detached_.contains(w->id);
        if (own && it == s.detached.end()) s.detached.push_back(w->session);
        if (!own && it != s.detached.end()) s.detached.erase(it);
    }
    if (recorded || s != SessionState{}) project.set_session(s);
}

void Workspaces::restore_session(const ProjectFile& project) {
    const SessionState s = project.session().value_or(SessionState{});
    for (const WorkspaceInfo* w : registry_.all()) {
        if (w->session.empty()) continue;
        if (is_open(w->id) && std::ranges::find(s.detached, w->session) != s.detached.end()) detached_.insert(w->id);
        else detached_.erase(w->id);
        if (w->session == s.workspace) open(w->id);
    }
    // One stays in the main window.
    if (std::ranges::all_of(open_, [&](const std::string& id) { return detached_.contains(id); }) && !open_.empty()) {
        detached_.erase(*open_.begin());
        open(*open_.begin());
    }
    restored_front_ = active_;
}

bool Workspaces::load_java_layout(std::string_view id) {
    const WorkspaceInfo* w = registry_.find(id);
    if (!w || !JavaLayout::find(java_layouts_, w->workspace->java_panels())) return false;
    as_in_java_.insert(w->id);
    return true;
}

void Workspaces::place(WorkspaceInfo& w, ImGuiID dock, ImVec2 size) {
    const std::string key = std::string(pref::kLayoutPrefix) + w.id;
    const auto build = [&](bool as_in_java) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, size);
        const auto java = as_in_java ? JavaLayout::find(java_layouts_, w.workspace->java_panels()) : std::nullopt;
        if (java) {
            java->build(dock, size);
            log_info("{}: the panels are where they were in the Java editor ({})", w.title, to_utf8(java->file()));
        } else {
            w.workspace->build_layout(dock, size);
        }
        ImGui::DockBuilderFinish(dock);
        preferences_.set(key, w.layout_version);
        reset_.erase(w.id);
        as_in_java_.erase(w.id);
    };
    if (reset_.contains(w.id)) return build(false);
    if (as_in_java_.contains(w.id)) return build(true);
    if (checked_.insert(w.id).second) {
        const ImGuiDockNode* saved = ImGui::DockBuilderGetNode(dock);
        if (!saved || !saved->IsSplitNode() || preferences_.integer(key, 0) != w.layout_version) return build(true);
        unproven_.insert(w.id);
        return;
    }
    // A saved arrangement that holds none of the panels is another program's or a lost file's. Once they have been drawn
    // it shows.
    if (!unproven_.contains(w.id) ||
        std::ranges::none_of(w.workspace->panels(), [](const std::string& p) { return ImGui::FindWindowByName(p.c_str()); })) {
        return;
    }
    unproven_.erase(w.id);
    if (!holds_window(ImGui::DockBuilderGetNode(dock))) build(true);
}

void Workspaces::draw_dock(WorkspaceInfo& w, float seconds) {
    w.workspace->draw_toolbar();
    const ImGuiID dock = dock_space_id(w.id);
    const float footer = w.workspace->footer_height(), height = ImGui::GetContentRegionAvail().y - footer;
    if (height > 0 && w.workspace->draw_beside(height) > 0) ImGui::SameLine(0, 0);
    const ImVec2 size{ImGui::GetContentRegionAvail().x, height};
    if (size.x > 0 && size.y > 0) {
        place(w, dock, size);
        ImGui::DockSpace(dock, size);
    }
    w.workspace->draw_footer();
    w.workspace->draw_panels(seconds, true);
}

namespace {

std::string own_window(const WorkspaceInfo& w) { return "Open Mason Toolset - " + w.title + "###own-" + w.id; }

void cross(ImDrawList& draw, ImVec2 c, float r, ImU32 color) {
    draw.AddLine({c.x - r, c.y - r}, {c.x + r, c.y + r}, color, 1.3f);
    draw.AddLine({c.x + r, c.y - r}, {c.x - r, c.y + r}, color, 1.3f);
}

// A box with an arrow that leaves it: this lives in another window.
void out_of_box(ImDrawList& draw, ImVec2 at, float s, ImU32 color) {
    const auto line = [&](float x0, float y0, float x1, float y1) {
        draw.AddLine({at.x + s * x0, at.y + s * y0}, {at.x + s * x1, at.y + s * y1}, color, 1.3f);
    };
    line(0.45f, 0.2f, 0, 0.2f), line(0, 0.2f, 0, 1), line(0, 1, 0.8f, 1), line(0.8f, 1, 0.8f, 0.55f);
    line(0.4f, 0.6f, 1, 0), line(1, 0, 0.58f, 0), line(1, 0, 1, 0.42f);
}

}  // namespace

WorkspaceInfo* Workspaces::draw_tabs(std::string& wanted_close) {
    WorkspaceInfo* front = nullptr;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {14, 5});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, {2, 4});
    const float close_width = std::exchange(ImGui::GetStyle().TabCloseButtonMinWidthUnselected, -1.f);  // always there
    const auto close_item = [&](const WorkspaceInfo& w) {
        if (!w.closable) return;
        ImGui::Separator();
        if (ImGui::MenuItem(("Close " + w.title).c_str())) wanted_close = w.id;
    };
    {
        const RightClickGuard guard;
        if (ImGui::BeginTabBar("##workspaces", ImGuiTabBarFlags_FittingPolicyScroll)) {
            for (WorkspaceInfo* w : registry_.all()) {
                if (!open_.contains(w->id) || detached_.contains(w->id)) continue;
                const bool can_detach = this->can_detach(w->id);
                bool keep = true;
                const ImGuiTabItemFlags flags = ImGuiTabItemFlags_NoReorder | (select_ == w->id ? ImGuiTabItemFlags_SetSelected : 0);
                const bool selected = ImGui::BeginTabItem((w->title + "###" + w->id).c_str(), w->closable ? &keep : nullptr, flags);
                if (ImGui::IsItemHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !w->description.empty()) {
                    ImGui::SetTooltip("%s", w->description.c_str());
                }
                if (can_detach && ImGui::IsItemActive() && std::abs(ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y) > 24) {
                    torn_off_[w->id] = ImGui::GetMousePos();
                    ImGui::ResetMouseDragDelta(ImGuiMouseButton_Left);
                    detached_.insert(w->id);
                }
                const std::string popup = "##menu-" + w->id;
                guard.menu(popup.c_str());
                if (ImGui::BeginPopup(popup.c_str())) {
                    if (ImGui::MenuItem("Open in New Window", "", false, can_detach)) detached_.insert(w->id);
                    if (!can_detach && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip("The main window keeps at least one tab:\ndock another one back first");
                    }
                    close_item(*w);
                    ImGui::EndPopup();
                }
                if (selected) {
                    front = w;
                    ImGui::EndTabItem();
                }
                if (!keep) wanted_close = w->id;
            }
            for (WorkspaceInfo* w : registry_.all()) {
                if (!open_.contains(w->id) || !detached_.contains(w->id)) continue;
                draw_detached_tab(*w, wanted_close);
                const std::string popup = "##out-menu-" + w->id;
                guard.menu(popup.c_str());
                if (ImGui::BeginPopup(popup.c_str())) {
                    if (ImGui::MenuItem("Dock Back into Main Window")) detached_.erase(w->id), select_ = w->id;
                    close_item(*w);
                    ImGui::EndPopup();
                }
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::GetStyle().TabCloseButtonMinWidthUnselected = close_width;
    ImGui::PopStyleVar(2);
    return front;
}

void Workspaces::draw_detached_tab(WorkspaceInfo& w, std::string& wanted_close) {
    // The spaces make room for the pictures.
    const bool pressed = ImGui::TabItemButton((w.title + (w.closable ? "     " : "  ") + "###out-" + w.id).c_str(), ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip);
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    float right = high.x - ImGui::GetStyle().FramePadding.x;
    bool over_close = false;
    if (w.closable) {
        const float box = ImGui::GetFontSize();
        const ImVec2 at{right - box, (low.y + high.y - box) / 2}, middle{at.x + box / 2, at.y + box / 2};
        over_close = hovered && ImGui::IsMouseHoveringRect(at, {at.x + box, at.y + box});
        if (over_close) draw.AddCircleFilled(middle, box / 2, ImGui::GetColorU32(ImGui::IsMouseDown(ImGuiMouseButton_Left) ? ImGuiCol_ButtonActive : ImGuiCol_ButtonHovered));
        cross(draw, middle, box * 0.25f, text);
        right = at.x - ImGui::GetStyle().ItemInnerSpacing.x;
    }
    const float size = ImGui::GetFontSize() * 0.72f;
    out_of_box(draw, {right - size, (low.y + high.y - size) / 2}, size, text);
    if (pressed) (over_close ? wanted_close : raise_) = w.id;
    if (hovered) ImGui::SetTooltip("%s", (over_close ? "Close " + w.title : w.title + " is in its own window").c_str());
}

// Which the desktop's window manager decorates and moves.
void Workspaces::draw_own_window(WorkspaceInfo& w, float seconds) {
    ImGuiWindowClass own;
    own.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
    own.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    constexpr ImVec2 kSize{1440, 900};
    if (const auto torn = torn_off_.find(w.id); torn != torn_off_.end()) {
        ImGui::SetNextWindowPos({torn->second.x - 120, torn->second.y - 16});
        torn_off_.erase(torn);
    } else {
        const ImVec2 middle = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos({middle.x - kSize.x / 2, middle.y - kSize.y / 2}, ImGuiCond_FirstUseEver);
    }
    ImGui::SetNextWindowSize(kSize, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowClass(&own);
    const bool raise = raise_ == w.id;
    if (raise) raise_.clear(), ImGui::SetNextWindowFocus();
    bool keep = true;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4, 2});
    const bool visible = ImGui::Begin(own_window(w).c_str(), &keep,
                                      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (ImGuiViewport* const v = ImGui::GetWindowViewport(); raise && v != ImGui::GetMainViewport() && v->PlatformWindowCreated) {
        if (const auto focus = ImGui::GetPlatformIO().Platform_SetWindowFocus) focus(v);
    }
    if (visible) draw_dock(w, seconds);
    else w.workspace->draw_panels(seconds, false);
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_DockHierarchy)) focused_ = w.id;
    ImGui::End();
    if (!keep) {
        detached_.erase(w.id);
        if (w.closable) select_ = w.id;
    }
}

void Workspaces::draw(float seconds) {
    std::string wanted_close;
    const std::string asked = select_;
    WorkspaceInfo* front = draw_tabs(wanted_close);
    if (select_ == asked) select_.clear();  // else a tab's menu chose one, for the next frame
    // ImGui's strip shows what was asked for a frame later.
    if (is_open(asked) && !is_detached(asked)) front = registry_.find(asked);
    active_ = front && !detached_.contains(front->id) ? front->id : "";
    if (front && active_ == front->id) draw_dock(*front, seconds);
    else if (!front) hint("No workspace is open. The Tools menu lists them.");

    focused_.clear();
    for (WorkspaceInfo* w : registry_.all()) {
        if (!open_.contains(w->id) || w->id == active_) continue;
        if (detached_.contains(w->id)) draw_own_window(*w, seconds);
        else w->workspace->draw_panels(seconds, false);
    }
    if (!wanted_close.empty()) ask_to_close(wanted_close);
    if (active_ == told_front_ && detached_ == told_detached_) return;
    told_front_ = active_;
    told_detached_ = detached_;
    if (on_change) on_change();
}

}  // namespace mason::editor
