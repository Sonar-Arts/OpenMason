#include "app/workspaces.hpp"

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

void Workspaces::place(WorkspaceInfo& w, ImGuiID dock, ImVec2 size) {
    const std::string key = std::string(pref::kLayoutPrefix) + w.id;
    const auto build = [&] {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, size);
        w.workspace->build_layout(dock, size);
        ImGui::DockBuilderFinish(dock);
        preferences_.set(key, w.layout_version);
        reset_.erase(w.id);
    };
    if (reset_.contains(w.id)) return build();
    if (checked_.insert(w.id).second) {
        const ImGuiDockNode* saved = ImGui::DockBuilderGetNode(dock);
        if (!saved || !saved->IsSplitNode() || preferences_.integer(key, 0) != w.layout_version) return build();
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
    if (!holds_window(ImGui::DockBuilderGetNode(dock))) build();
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
    if (!wanted_close.empty()) close(wanted_close);
}

}  // namespace mason::editor
