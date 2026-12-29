#include "app/workspaces.hpp"

#include "app/java_layout.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"

#include <imgui_internal.h>

#include <algorithm>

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
    if (detached_.contains(std::string(id))) return;
    active_ = select_ = id;
}

void Workspaces::close(std::string_view id) {
    open_.erase(std::string(id));
    detached_.erase(std::string(id));
    if (active_ == id) active_.clear();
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
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x > 0 && size.y > 0) {
        place(w, dock, size);
        ImGui::DockSpace(dock, size);
    }
    w.workspace->draw_panels(seconds, true);
}

void Workspaces::draw(float seconds) {
    const std::string front_before = active_;
    const std::set<std::string> detached_before = detached_;
    std::string wanted_close;
    WorkspaceInfo* front = nullptr;
    {
        const RightClickGuard guard;
        if (ImGui::BeginTabBar("##workspaces", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll)) {
            for (WorkspaceInfo* w : registry_.all()) {
                if (!open_.contains(w->id) || detached_.contains(w->id)) continue;
                bool keep = true;
                const ImGuiTabItemFlags flags = select_ == w->id ? ImGuiTabItemFlags_SetSelected : 0;
                const bool selected = ImGui::BeginTabItem((w->title + "###" + w->id).c_str(), w->closable ? &keep : nullptr, flags);
                const std::string popup = "##menu-" + w->id;
                guard.menu(popup.c_str());
                if (ImGui::BeginPopup(popup.c_str())) {
                    if (ImGui::MenuItem("Open in Own Window")) detached_.insert(w->id);
                    if (ImGui::MenuItem("Reset Layout")) reset_layout(w->id);
                    if (w->closable && ImGui::MenuItem("Close")) keep = false;
                    ImGui::EndPopup();
                }
                if (selected) {
                    front = w;
                    ImGui::EndTabItem();
                }
                if (!keep) wanted_close = w->id;
            }
            ImGui::EndTabBar();
        }
    }
    select_.clear();
    active_ = front ? front->id : "";
    if (front) draw_dock(*front, seconds);
    else hint("No workspace is open. The View menu lists them.");

    for (WorkspaceInfo* w : registry_.all()) {
        if (!open_.contains(w->id) || w == front) continue;
        if (!detached_.contains(w->id)) {
            w->workspace->draw_panels(seconds, false);
            continue;
        }
        // A window the desktop's window manager decorates and moves.
        ImGuiWindowClass own;
        own.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
        own.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
        ImGui::SetNextWindowClass(&own);
        const ImVec2 main = ImGui::GetMainViewport()->Size;
        ImGui::SetNextWindowSize({main.x * 0.7f, main.y * 0.7f}, ImGuiCond_FirstUseEver);
        bool keep = true;
        const bool visible = ImGui::Begin((w->title + " - Open Mason###own-" + w->id).c_str(), &keep, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse);
        if (visible) draw_dock(*w, seconds);
        else w->workspace->draw_panels(seconds, false);
        ImGui::End();
        if (!keep) {
            detached_.erase(w->id);
            select_ = w->id;
        }
    }
    if (!wanted_close.empty()) ask_to_close(wanted_close);
    if (on_change && (active_ != front_before || detached_ != detached_before)) on_change();
}

}  // namespace mason::editor
