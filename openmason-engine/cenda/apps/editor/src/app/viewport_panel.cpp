#include "app/viewport_panel.hpp"

#include <algorithm>

namespace mason::editor {

Viewport& ViewportPanel::viewport() {
    if (!viewport_) viewport_ = std::make_unique<Viewport>();
    return *viewport_;
}

void ViewportPanel::work(const Hold& hold, const Eye& eye, ImVec2 mouse, bool hovered, bool active) {
    Gizmo& g = hold.gizmo;
    if (!g.dragging()) {
        if (!hovered) return g.leave();
        if (!active || ImGui::IsMouseClicked(ImGuiMouseButton_Left)) g.hover(eye, mouse.x, mouse.y);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyShift) g.press(mouse.x, mouse.y, hold.now());
        return;
    }
    const Transform before = g.start();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        g.release();
        return hold.set(before);
    }
    const ImVec2 moved = ImGui::GetIO().MouseDelta;
    if (moved.x != 0 || moved.y != 0) {
        if (const auto t = g.drag(eye, mouse.x, mouse.y)) hold.set(*t);
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    g.release();
    if (hold.now() != before) hold.done(before);
}

void ViewportPanel::work(const Points& points, const Eye& eye, ImVec2 mouse, bool hovered) {
    if (!points.drag.held()) {
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyShift && points.drag.press(eye, mouse.x, mouse.y, points.all)) {
            points.taken(*points.drag.held());
        }
        return;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        points.drag.release();
        return points.let_go();
    }
    const ImVec2 moved = ImGui::GetIO().MouseDelta;
    if ((moved.x != 0 || moved.y != 0) && points.drag.drag(eye, mouse.x, mouse.y)) points.moved(*points.drag.held());
}

ViewportPanel::Result ViewportPanel::draw(Camera& camera, const std::function<void(int, int)>& render, const Hold* hold, EyesView* eyes,
                                          const Points* points, bool tool) {
    walking_ = false;
    Result r;
    r.at = ImGui::GetCursorScreenPos();
    r.size = ImGui::GetContentRegionAvail();
    if (r.size.x < 1 || r.size.y < 1) return r;
    // A viewport only knows its own scale when panels may leave the main window.
    const float own = ImGui::GetWindowViewport()->FramebufferScale.x;
    r.scale = own > 0 ? own : ImGui::GetIO().DisplayFramebufferScale.x;
    const int width = std::max(1, static_cast<int>(r.size.x * r.scale)), height = std::max(1, static_cast<int>(r.size.y * r.scale));

    ImGui::InvisibleButton("##view", r.size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const ImGuiIO& io = ImGui::GetIO();
    const bool active = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
    const ImVec2 mouse{io.MousePos.x - r.at.x, io.MousePos.y - r.at.y};
    const Eye eye{camera.view(), camera.projection(static_cast<float>(width) / static_cast<float>(height)), r.size.x, r.size.y};
    if (hold) work(*hold, eye, mouse, hovered, active);
    const bool grabbed = points && points->drag.held();
    if (points && !eyes) work(*points, eye, mouse, hovered);
    // In the frame it is let go, too: that is no click.
    const bool held = (hold && hold->gizmo.dragging()) || grabbed || (points && points->drag.held());
    const bool dragged = io.MouseDragMaxDistanceSqr[0] >= io.MouseDragThreshold * io.MouseDragThreshold;
    if (eyes) {
        if (active) eyes->turn(io.MouseDelta.x, io.MouseDelta.y);
        if (hovered) eyes->zoom(io.MouseWheel);
    } else if (active && !held) {
        constexpr float turn = 0.1f;  // degrees a pixel, before the sensitivity
        const bool pan = ImGui::IsMouseDown(ImGuiMouseButton_Middle) || (io.KeyShift && !tool);
        if (pan) camera.pan(io.MouseDelta.x, io.MouseDelta.y);
        else if (!tool) camera.rotate(io.MouseDelta.x * turn, -io.MouseDelta.y * turn);
    }
    if (hovered && !held && !eyes && io.MouseWheel != 0) camera.zoom(-io.MouseWheel);

    if (camera.mode() == Camera::Mode::walk && !eyes && !held && !io.WantTextInput &&
        (ImGui::IsWindowFocused() || ImGui::IsWindowHovered() || active)) {
        const auto way = [&](ImGuiKey to, ImGuiKey back) {
            return io.DeltaTime * static_cast<float>(int{ImGui::IsKeyDown(to)} - int{ImGui::IsKeyDown(back)});
        };
        const float down = ImGui::IsKeyDown(ImGuiKey_LeftCtrl) || ImGui::IsKeyDown(ImGuiKey_RightCtrl) ? io.DeltaTime : 0;
        camera.walk(way(ImGuiKey_W, ImGuiKey_S), way(ImGuiKey_D, ImGuiKey_A), (ImGui::IsKeyDown(ImGuiKey_Space) ? io.DeltaTime : 0) - down);
        walking_ = true;  // also before one of the keys is down: the first press is no command either
    }

    render(width, height);
    // GL's rows go upwards.
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(viewport().texture()), r.at, {r.at.x + r.size.x, r.at.y + r.size.y}, {0, 1}, {1, 0});
    const bool free = hovered && !held && !tool && (!hold || hold->gizmo.hovered() == Gizmo::Handle::none);
    if (free) {
        r.mouse = PickQuery{};
        r.mouse->x = mouse.x * r.scale;
        r.mouse->y = mouse.y * r.scale;
        r.mouse->reach *= r.scale;
        r.mouse->vertex_size *= r.scale;
        r.clicked = ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::IsItemDeactivated() && !dragged;
    }
    return r;
}

}  // namespace mason::editor
