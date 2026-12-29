// The document as it looks, to work on: its tabs and toolbar, the canvas (canvas_view.hpp) and the line below. Java: DesignerPanel.
#pragma once

#include "app/uidoc/canvas_view.hpp"

namespace mason::editor::uiwork {

class DesignerPanel {
public:
    static constexpr const char* kTitle = "Designer###uiDesigner";
    // What only the workspace can do.
    struct Ask {
        std::function<void(Template)> create = [](Template) {};           // the dialog for a new document
        std::function<void()> open = [] {}, graphs = [] {};               // a file dialog; the window with the graphs
        std::function<void(const fs::path&)> open_file = [](const fs::path&) {};
        std::function<void(const std::vector<UiDocumentPtr>&)> close = [](const std::vector<UiDocumentPtr>&) {};  // asks about unsaved ones
        std::function<int()> errors = [] { return 0; };                   // in the diagnostics
    };
    DesignerPanel(Shared& shared, Ask ask) : s_(shared), ask_(std::move(ask)), canvas_(shared) {}
    void draw(float seconds);
    void draw_nothing() { canvas_.let_go(); }  // instead of draw() while the workspace is not on the screen
    void offer_recovery(const UiDocumentPtr& d, const Recovery::Slot& slot);  // in a banner above its canvas
    bool dragging() const { return canvas_.dragging(); }                      // on the canvas
    bool preview_has_keyboard() const { return canvas_.preview_has_keyboard(); }  // a running document takes the keys

private:
    void tabs();
    void toolbar(UiDocument& d);
    void frame_controls(DocumentView& v, float h);
    void zoom_control(DocumentView& v);
    void overlay_controls(float h);
    void snap_controls(float h);
    void align_controls(float h);
    void second_row(UiDocument& d, Stage& stage);
    void banner(UiDocument& d);
    void status(UiDocument& d, float width, float height);
    std::string summary(UiDocument& d);
    void welcome();

    Shared& s_;
    Ask ask_;
    CanvasView canvas_;
    const UiDocument* shown_tab_ = nullptr;
    std::vector<std::pair<std::weak_ptr<UiDocument>, Recovery::Slot>> recovered_;
};

}  // namespace mason::editor::uiwork
