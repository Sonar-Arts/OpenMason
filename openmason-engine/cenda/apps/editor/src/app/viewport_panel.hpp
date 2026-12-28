// A 3D view in a panel, with the mouse: it turns, pans and zooms the camera, works a gizmo, and says where it was clicked.
#pragma once

#include "view/eyes.hpp"
#include "view/point_drag.hpp"
#include "view/viewport.hpp"

#include <functional>
#include <imgui.h>
#include <memory>

namespace mason::editor {

class ViewportPanel {
public:
    // A gizmo and what it moves. The object is changed while it is dragged; `done` gets what it was before, once, for undo.
    struct Hold {
        Gizmo& gizmo;
        std::function<Transform()> now;
        std::function<void(const Transform&)> set;
        std::function<void(const Transform& before)> done;
    };
    // Points the mouse can take hold of, before it turns the camera.
    struct Points {
        PointDrag& drag;
        std::vector<DragPoint> all;
        std::function<void(const DragPoint&)> taken, moved;
        std::function<void()> let_go;
    };
    struct Result {
        ImVec2 at{}, size{};             // on screen
        float scale = 1;                 // pixels of the picture a unit of that
        std::optional<PickQuery> mouse;  // over the picture, and nothing else is going on
        bool clicked = false;            // there; not at the end of a drag
    };
    // Fills the current window. `render` draws width x height pixels with viewport().render, after what the mouse did.
    // With `eyes` the mouse turns those, not the camera, and takes hold of nothing.
    Result draw(Camera& camera, const std::function<void(int width, int height)>& render, const Hold* hold = nullptr, EyesView* eyes = nullptr,
                const Points* points = nullptr);

    Viewport& viewport();  // made when first asked for; throws std::runtime_error

private:
    void work(const Hold& hold, const Eye& eye, ImVec2 mouse, bool hovered, bool active);
    static void work(const Points& points, const Eye& eye, ImVec2 mouse, bool hovered);

    std::unique_ptr<Viewport> viewport_;
};

}  // namespace mason::editor
