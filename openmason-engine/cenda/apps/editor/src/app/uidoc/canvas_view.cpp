#include "app/uidoc/canvas_view.hpp"

#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "view/gl.hpp"

#include <cmath>
#include <format>

namespace mason::editor::uiwork {

namespace {

constexpr float kRuler = 18, kSideRuler = 34;  // the one at the side is wider, so that its numbers can be read

bool light_theme() {
    const ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z > 0.5f;
}

ImU32 toned(Tone t, float alpha) {
    const ImVec4 c = tone(t);
    return ImGui::ColorConvertFloat4ToU32({c.x, c.y, c.z, alpha});
}

int modifiers() {
    const ImGuiIO& io = ImGui::GetIO();
    return (io.KeyShift ? GLFW_MOD_SHIFT : 0) | (io.KeyCtrl ? GLFW_MOD_CONTROL : 0) | (io.KeyAlt ? GLFW_MOD_ALT : 0) | (io.KeySuper ? GLFW_MOD_SUPER : 0);
}

}  // namespace

std::string short_number(float v) {
    if (v == std::rint(v)) return std::to_string(static_cast<int>(v));
    std::string s = std::format("{:.2f}", v);
    s.erase(s.find_last_not_of('0') + 1);
    return s;
}

std::optional<ImVec2> CanvasView::pointer() const {
    if (!pointer_ || s_.doc() == nullptr) return std::nullopt;
    const float scale = s_.view()->scale();
    return ImVec2(pointer_->x / scale, pointer_->y / scale);
}

void CanvasView::let_go() {
    keys_.reset();
    preview_has_keyboard_ = false;
}

void CanvasView::draw(float width, float height, bool window_focused, float seconds) {
    DocumentView& v = *s_.view();
    ImDrawList& dl = *ImGui::GetWindowDrawList();
    const ImVec2 from = ImGui::GetCursorScreenPos(), to{from.x + width, from.y + height};
    const ImVec2 origin{from.x + (s_.show_rulers ? kSideRuler : 0), from.y + (s_.show_rulers ? kRuler : 0)}, room{to.x - origin.x, to.y - origin.y};
    Now n{*s_.doc(), *s_.stage(), v, v.transform, dl, false, ImGui::GetMousePos()};
    n.at.set_origin(origin.x, origin.y);
    n.at.sharpen(true);
    const bool resized = std::abs(room.x - last_room_.x) > 1 || std::abs(room.y - last_room_.y) > 1;
    last_room_ = room;
    if ((v.fit_pending || (v.auto_fit && resized)) && room.x > 50 && room.y > 50) {
        n.at.fit(0, 0, static_cast<float>(v.frame_width), static_cast<float>(v.frame_height), room.x, room.y, 36, 1);
        v.fit_pending = false;
    }
    if (std::exchange(s_.frame_selection, false)) frame_selection(n, room);

    dl.AddRectFilled(from, to, light_theme() ? glyphs::rgba(0.80f, 0.81f, 0.83f, 1) : glyphs::rgba(0.085f, 0.09f, 0.10f, 1));
    dl.PushClipRect(origin, to, true);
    draw_backdrop(n, origin, to);

    ImGui::SetCursorScreenPos(from);
    ImGui::InvisibleButton("##uiCanvas", {width, height}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    n.hovered = ImGui::IsItemHovered();
    draw_document(n, seconds);
    pointer_ = n.hovered ? std::optional(ImVec2(n.at.to_frame_x(n.mouse.x), n.at.to_frame_y(n.mouse.y))) : std::nullopt;

    const bool preview = n.stage.mode() == Stage::Mode::preview;
    Screen* const ui = n.stage.screen();
    if (preview) {
        run_preview(n, window_focused);
    } else {
        let_go();
        if (ui != nullptr) {
            design(n, *ui);
            draw_overlays(n, *ui);
        }
    }
    pan_and_zoom(n);
    if (!preview && ui != nullptr) drop_from_palette(n, *ui);
    dl.PopClipRect();
    if (s_.show_rulers) draw_rulers(n, from, {width, height});
}

// --- The picture ----------------------------------------------------------------------------------------------

void CanvasView::draw_document(const Now& n, float seconds) {
    const DocumentView& v = n.view;
    const ImVec2 from = screen(n, 0, 0), to = screen(n, static_cast<float>(v.frame_width), static_cast<float>(v.frame_height));
    for (int i = 4; i >= 1; i--) {
        const auto by = static_cast<float>(i * 2);
        n.dl.AddRectFilled({from.x - by, from.y - by + 3}, {to.x + by, to.y + by + 3}, glyphs::rgba(0, 0, 0, 0.05f), 4);
    }
    std::erase_if(surfaces_, [](const auto& s) { return s.second.document.expired(); });
    Surface& surface = surfaces_[&n.doc];
    if (!surface.picture) {
        for (const UiDocumentPtr& d : s_.documents.all()) {
            if (d.get() == &n.doc) surface.document = d;
        }
        surface.picture = std::make_unique<UiSurface>();
    }
    // In a window of its own a picture of the graphics card flickers on Mesa under XWayland: there the CPU paints.
    const bool own_window = ImGui::GetWindowViewport()->ID != ImGui::GetMainViewport()->ID;
    UiSurface& picture = *surface.picture;
    picture.set_path(s_.gpu && !own_window ? UiSurface::Path::gpu : UiSurface::Path::raster);
    bool shown = false;
    std::string why = "Preparing...";
    try {
        shown = n.stage.paint(v.frame_width, v.frame_height, v.ui_scale, v.pixel_ratio, static_cast<double>(seconds), picture.texture() == 0,
                              [&](int w, int h, const std::function<void(mp_surface&)>& draw) { picture.paint(w, h, draw); }) && picture.texture() != 0;
        if (!n.stage.error().empty()) why = "Cannot show this document: " + n.stage.error();
    } catch (const std::exception& e) {
        why = std::string("Cannot show this document: ") + e.what();
    }
    if (shown) {
        // Smooth when it is shrunk; enlarged, its pixels stay what they are.
        const bool sharp = n.at.zoom() >= 1.99f;
        if (sharp) n.dl.AddCallback(ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest, nullptr);
        n.dl.AddImage(static_cast<ImTextureID>(picture.texture()), from, to, {0, 0}, {picture.u1(), picture.v1()});
        if (sharp) n.dl.AddCallback(ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear, nullptr);
    } else {
        n.dl.AddRectFilled(from, to, widgets::frame(1));
        n.dl.AddText({from.x + 12, from.y + 12}, toned(Tone::error, 1), why.c_str());
    }
    const bool preview = n.stage.mode() == Stage::Mode::preview;
    n.dl.AddRect({from.x - 1, from.y - 1}, {to.x + 1, to.y + 1}, preview ? toned(Tone::warning, 0.95f) : widgets::border(0.9f), 0, preview ? 3.f : 1.f);
    const std::string head = std::format("{}   {} x {}   UI {}x{}{}", n.doc.title(), v.frame_width, v.frame_height, short_number(v.ui_scale),
                                         v.pixel_ratio != 1 ? "   DPI " + short_number(v.pixel_ratio) + "x" : "", preview ? "   PREVIEW" : "");
    n.dl.AddText({from.x, from.y - ImGui::GetTextLineHeight() - 6}, preview ? toned(Tone::warning, 1) : widgets::dim(1), head.c_str());
}

void CanvasView::draw_backdrop(const Now& n, ImVec2 from, ImVec2 to) const {
    float step = 100 * n.view.scale();
    while (step * n.at.zoom() < 40) step *= 2;
    while (step * n.at.zoom() > 160) step /= 2;
    const ImU32 color = light_theme() ? glyphs::rgba(0, 0, 0, 0.06f) : glyphs::rgba(1, 1, 1, 0.035f);
    for (float x = std::floor(n.at.to_frame_x(from.x) / step) * step; n.at.to_screen_x(x) < to.x; x += step) {
        const float at = n.at.to_screen_x(x);
        n.dl.AddLine({at, from.y}, {at, to.y}, color, 1);
    }
    for (float y = std::floor(n.at.to_frame_y(from.y) / step) * step; n.at.to_screen_y(y) < to.y; y += step) {
        const float at = n.at.to_screen_y(y);
        n.dl.AddLine({from.x, at}, {to.x, at}, color, 1);
    }
}

void CanvasView::draw_rulers(const Now& n, ImVec2 at, ImVec2 size) const {
    const ImU32 back = widgets::window(1), ink = widgets::dim(0.9f), line = widgets::border(0.9f);
    const ImVec2 end{at.x + size.x, at.y + size.y}, inner{at.x + kSideRuler, at.y + kRuler};
    n.dl.AddRectFilled(at, {end.x, inner.y}, back);
    n.dl.AddRectFilled(at, {inner.x, end.y}, back);
    n.dl.AddLine({at.x, inner.y}, {end.x, inner.y}, line, 1);
    n.dl.AddLine({inner.x, at.y}, {inner.x, end.y}, line, 1);
    const float scale = n.view.scale();
    float step = 10;  // between two numbers, in logical pixels
    while (step * scale * n.at.zoom() < 50) step *= step >= 100 && std::fmod(step, 250.f) != 0 ? 2.5f : 2;
    const float minor = step / 5;
    const auto numbered = [&](float v) { return std::abs(static_cast<double>(v / step) - std::rint(static_cast<double>(v / step))) < 1e-3; };

    n.dl.PushClipRect({inner.x, at.y}, {end.x, inner.y}, true);
    for (float v = std::floor(n.at.to_frame_x(inner.x) / scale / minor) * minor; n.at.to_screen_x(v * scale) < end.x; v += minor) {
        const float x = n.at.to_screen_x(v * scale);
        const bool major = numbered(v);
        n.dl.AddLine({x, at.y + (major ? 4 : kRuler - 5)}, {x, inner.y}, major ? ink : line, 1);
        if (major) n.dl.AddText({x + 3, at.y + 1}, ink, std::to_string(whole(v)).c_str());
    }
    if (n.hovered) n.dl.AddLine({n.mouse.x, at.y}, {n.mouse.x, inner.y}, widgets::accent(1), 1);
    n.dl.PopClipRect();

    n.dl.PushClipRect({at.x, inner.y}, {inner.x, end.y}, true);
    for (float v = std::floor(n.at.to_frame_y(inner.y) / scale / minor) * minor; n.at.to_screen_y(v * scale) < end.y; v += minor) {
        const float y = n.at.to_screen_y(v * scale);
        const bool major = numbered(v);
        n.dl.AddLine({at.x + (major ? kSideRuler - 10 : kSideRuler - 5), y}, {inner.x, y}, major ? ink : line, 1);
        if (major) n.dl.AddText({at.x + 3, y + 1}, ink, std::to_string(whole(v)).c_str());
    }
    if (n.hovered) n.dl.AddLine({at.x, n.mouse.y}, {inner.x, n.mouse.y}, widgets::accent(1), 1);
    n.dl.PopClipRect();
    n.dl.AddRectFilled(at, inner, back);
}

// --- Where it is ----------------------------------------------------------------------------------------------

void CanvasView::pan_and_zoom(const Now& n) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool preview = n.stage.mode() == Stage::Mode::preview;
    if (n.hovered && (ImGui::IsMouseClicked(2) || (!preview && ImGui::IsMouseClicked(1)))) right_drag_ = false;
    const bool by_right = ImGui::IsMouseDragging(1, 3), by_space = ImGui::IsKeyDown(ImGuiKey_Space) && ImGui::IsMouseDown(0);
    if (n.hovered && (ImGui::IsMouseDragging(2, 1) || (!preview && (by_right || by_space)))) {
        if (by_right) right_drag_ = true;
        n.at.pan_by(io.MouseDelta.x, io.MouseDelta.y);
        n.view.auto_fit = false;
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    if (!ImGui::IsMouseDown(1) && !ImGui::IsMouseReleased(1)) right_drag_ = false;
    if (n.hovered && io.MouseWheel != 0 && (!preview || io.KeyCtrl)) {
        n.at.zoom_at(n.at.zoom() * static_cast<float>(std::pow(1.15, static_cast<double>(io.MouseWheel))), n.mouse.x, n.mouse.y);
        n.view.auto_fit = false;
    }
}

void CanvasView::frame_selection(const Now& n, ImVec2 room) const {
    std::optional<Box> around;
    if (Screen* const ui = n.stage.screen()) {
        for (const std::string& key : n.doc.selection()) {
            const Element el = ui->find(key);
            if (!el || el.rect().empty()) continue;
            const Box b = Box::of(el.rect());
            around = around ? b.united(*around) : b;
        }
    }
    if (!around) return n.at.fit(0, 0, static_cast<float>(n.view.frame_width), static_cast<float>(n.view.frame_height), room.x, room.y, 36, 1);
    n.at.fit(around->l, around->t, around->width(), around->height(), room.x, room.y, 80, 4);
    n.view.auto_fit = false;
}

// --- A document that runs ---------------------------------------------------------------------------------------

void CanvasView::run_preview(const Now& n, bool window_focused) {
    if (!keys_) keys_.emplace();
    const std::vector<KeyTap::Key> keys = std::exchange(keys_->keys, {});
    const std::vector<char32_t> characters = std::exchange(keys_->characters, {});
    Screen* const ui = n.stage.screen();
    if (ui == nullptr) return;
    const ImGuiIO& io = ImGui::GetIO();
    if (n.stage.held()) {
        const bool pressed = n.hovered && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1) || (!io.KeyCtrl && (io.MouseWheel != 0 || io.MouseWheelH != 0)));
        const bool typed = window_focused && !io.WantTextInput && !(keys.empty() && characters.empty());
        if (!pressed && !typed) return;  // the mouse only passes by
        n.stage.hold(false);
    }
    const ImVec2 corner = screen(n, 0, 0);
    const PreviewInput input{*ui, corner.x, corner.y, n.at.zoom()};
    const int mods = modifiers();
    if (!last_mouse_ || n.mouse.x != last_mouse_->x || n.mouse.y != last_mouse_->y || n.hovered != last_over_) {
        input.pointer_move(n.mouse.x, n.mouse.y, n.hovered);
        last_mouse_ = n.mouse;
        last_over_ = n.hovered;
    }
    for (int b = 0; b < 2; b++) {  // the middle one still moves the canvas
        if (ImGui::IsMouseClicked(b)) input.pointer_button(n.mouse.x, n.mouse.y, n.hovered, b, true, mods);
        if (ImGui::IsMouseReleased(b)) input.pointer_button(n.mouse.x, n.mouse.y, n.hovered, b, false, mods);
    }
    if ((io.MouseWheel != 0 || io.MouseWheelH != 0) && !io.KeyCtrl) input.wheel(n.mouse.x, n.mouse.y, n.hovered, io.MouseWheelH, io.MouseWheel, mods);
    const bool focused = window_focused && !io.WantTextInput;
    if (preview_had_focus_ && !focused) ui->window_focus_lost();
    preview_had_focus_ = focused;
    if (focused) {
        for (const KeyTap::Key& k : keys) ui->key(k.key, k.action, k.mods);
        for (const char32_t c : characters) ui->type(c);
    }
    preview_has_keyboard_ = focused && input.wants_keyboard();
    if (preview_has_keyboard_) ImGui::SetNextFrameWantCaptureKeyboard(true);
}

}  // namespace mason::editor::uiwork
