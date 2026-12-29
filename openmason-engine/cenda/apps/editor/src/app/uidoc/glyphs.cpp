#include "app/uidoc/glyphs.hpp"

#include "vocabulary.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::glyphs {

namespace {

std::string_view key(std::string_view type) {
    if (type.empty()) return {};
    if (type.find(':') != std::string_view::npos || mason::ui::author::is_widget_alias(type)) return kGameWidget;
    return type;
}

}  // namespace

void widget(ImDrawList* dl, std::string_view type, float x, float y, float s, ImU32 col) {
    const float t = std::max(1.f, s / 12.f);
    const std::string_view k = key(type);
    if (k == "Box") {
        dl->AddRect({x + s * 0.12f, y + s * 0.12f}, {x + s * 0.88f, y + s * 0.88f}, col, s * 0.12f, 0,
            t * 1.2f);
    } else if (k == "Label") {
        dl->AddLine({x + s * 0.18f, y + s * 0.2f}, {x + s * 0.82f, y + s * 0.2f}, col, t * 1.6f);
        dl->AddLine({x + s * 0.5f, y + s * 0.2f}, {x + s * 0.5f, y + s * 0.84f}, col, t * 1.6f);
    } else if (k == "Button") {
        dl->AddRectFilled({x + s * 0.08f, y + s * 0.26f}, {x + s * 0.92f, y + s * 0.74f}, with_alpha(col, 0.35f),
            s * 0.2f);
        dl->AddRect({x + s * 0.08f, y + s * 0.26f}, {x + s * 0.92f, y + s * 0.74f}, col, s * 0.2f, 0, t * 1.2f);
        dl->AddLine({x + s * 0.32f, y + s * 0.5f}, {x + s * 0.68f, y + s * 0.5f}, col, t * 1.4f);
    } else if (k == "Image") {
        dl->AddRect({x + s * 0.1f, y + s * 0.16f}, {x + s * 0.9f, y + s * 0.84f}, col, s * 0.08f, 0, t * 1.2f);
        dl->AddTriangleFilled({x + s * 0.18f, y + s * 0.76f}, {x + s * 0.42f, y + s * 0.44f},
            {x + s * 0.62f, y + s * 0.76f}, col);
        dl->AddTriangleFilled({x + s * 0.5f, y + s * 0.76f}, {x + s * 0.66f, y + s * 0.56f},
            {x + s * 0.82f, y + s * 0.76f}, col);
        dl->AddCircleFilled({x + s * 0.7f, y + s * 0.34f}, s * 0.07f, col);
    } else if (k == kGameWidget) {
        dl->AddRect({x + s * 0.1f, y + s * 0.1f}, {x + s * 0.9f, y + s * 0.9f}, col, s * 0.06f, 0, t * 1.2f);
        dl->AddRectFilled({x + s * 0.3f, y + s * 0.3f}, {x + s * 0.7f, y + s * 0.7f}, col, s * 0.04f);
    } else if (k == "DrawProvider") {
        dl->AddRect({x + s * 0.1f, y + s * 0.1f}, {x + s * 0.9f, y + s * 0.9f}, col, s * 0.06f, 0, t * 1.2f);
        dl->AddLine({x + s * 0.28f, y + s * 0.72f}, {x + s * 0.72f, y + s * 0.28f}, col, t * 1.8f);
        dl->AddCircleFilled({x + s * 0.28f, y + s * 0.72f}, s * 0.06f, col);
    } else if (k == "ScrollView") {
        dl->AddRect({x + s * 0.08f, y + s * 0.1f}, {x + s * 0.76f, y + s * 0.9f}, col, s * 0.06f, 0, t * 1.2f);
        dl->AddRectFilled({x + s * 0.82f, y + s * 0.18f}, {x + s * 0.92f, y + s * 0.5f}, col, s * 0.05f);
    } else if (k == "TextField") {
        dl->AddRect({x + s * 0.06f, y + s * 0.24f}, {x + s * 0.94f, y + s * 0.76f}, col, s * 0.08f, 0, t * 1.2f);
        dl->AddLine({x + s * 0.3f, y + s * 0.34f}, {x + s * 0.3f, y + s * 0.66f}, col, t * 1.4f);
    } else if (k == "ListView") {
        for (int i = 0; i < 3; ++i) {
            const float yy = y + s * (0.24f + static_cast<float>(i) * 0.26f);
            dl->AddCircleFilled({x + s * 0.18f, yy}, s * 0.07f, col);
            dl->AddLine({x + s * 0.34f, yy}, {x + s * 0.88f, yy}, col, t * 1.4f);
        }
    } else if (k == "Canvas") {
        dl->AddRect({x + s * 0.08f, y + s * 0.1f}, {x + s * 0.92f, y + s * 0.9f}, col, s * 0.06f, 0, t * 1.1f);
        dl->AddCircle({x + s * 0.36f, y + s * 0.42f}, s * 0.14f, col, 12, t * 1.2f);
        dl->AddTriangleFilled({x + s * 0.5f, y + s * 0.78f}, {x + s * 0.66f, y + s * 0.5f},
            {x + s * 0.82f, y + s * 0.78f}, col);
    } else if (k == "Instance") {
        component(dl, x, y, s, col);
    } else {
        dashed_rect(dl, x + s * 0.12f, y + s * 0.12f, x + s * 0.88f, y + s * 0.88f, col, t);
        dl->AddCircleFilled({x + s * 0.5f, y + s * 0.5f}, s * 0.08f, col);
    }
}

void component(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    const float cx = x + s / 2.f;
    const float cy = y + s / 2.f;
    const float r = s * 0.42f;
    dl->AddQuadFilled({cx, cy - r}, {cx + r, cy}, {cx, cy + r}, {cx - r, cy}, with_alpha(col, 0.45f));
    dl->AddQuad({cx, cy - r}, {cx + r, cy}, {cx, cy + r}, {cx - r, cy}, col, std::max(1.f, s / 10.f));
    dl->AddQuadFilled({cx, cy - r * 0.45f}, {cx + r * 0.45f, cy}, {cx, cy + r * 0.45f}, {cx - r * 0.45f, cy}, col);
}

ImU32 type_color(std::string_view type, float alpha) {
    const std::string_view k = key(type);
    if (k == "Box" || k == "ScrollView" || k == "ListView") {
        return rgba(0.36f, 0.66f, 0.88f, alpha);
    } else if (k == "Label" || k == "TextField") {
        return rgba(0.52f, 0.78f, 0.46f, alpha);
    } else if (k == "Button" || k == "Image") {
        return rgba(0.86f, 0.74f, 0.36f, alpha);
    } else if (k == kGameWidget || k == "DrawProvider" || k == "Canvas") {
        return rgba(0.92f, 0.56f, 0.30f, alpha);
    } else if (k == "Instance") {
        return rgba(0.70f, 0.52f, 0.92f, alpha);
    } else {
        return rgba(0.62f, 0.64f, 0.68f, alpha);
    }
}

void eye(ImDrawList* dl, float x, float y, float s, ImU32 col, bool open) {
    const float cx = x + s / 2.f;
    const float cy = y + s / 2.f;
    const float t = std::max(1.f, s / 11.f);
    dl->AddBezierCubic({x + s * 0.06f, cy}, {x + s * 0.3f, y + s * 0.16f}, {x + s * 0.7f, y + s * 0.16f},
        {x + s * 0.94f, cy}, col, t, 12);
    dl->AddBezierCubic({x + s * 0.06f, cy}, {x + s * 0.3f, y + s * 0.84f}, {x + s * 0.7f, y + s * 0.84f},
        {x + s * 0.94f, cy}, col, t, 12);
    if (open) {
        dl->AddCircleFilled({cx, cy}, s * 0.14f, col);
    } else {
        dl->AddLine({x + s * 0.16f, y + s * 0.84f}, {x + s * 0.84f, y + s * 0.16f}, col, t * 1.2f);
    }
}

void lock(ImDrawList* dl, float x, float y, float s, ImU32 col, bool locked) {
    const float t = std::max(1.f, s / 11.f);
    dl->AddRectFilled({x + s * 0.2f, y + s * 0.46f}, {x + s * 0.8f, y + s * 0.9f}, col, s * 0.08f);
    const float right = locked ? x + s * 0.68f : x + s * 0.88f;
    dl->AddBezierCubic({x + s * 0.32f, y + s * 0.46f}, {x + s * 0.32f, y + s * 0.06f}, {right, y + s * 0.06f},
        {right, y + s * (locked ? 0.46f : 0.3f)}, col, t * 1.2f, 12);
}

void link(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    const float t = std::max(1.f, s / 10.f);
    dl->AddRect({x + s * 0.08f, y + s * 0.34f}, {x + s * 0.56f, y + s * 0.66f}, col, s * 0.16f, 0, t);
    dl->AddRect({x + s * 0.44f, y + s * 0.34f}, {x + s * 0.92f, y + s * 0.66f}, col, s * 0.16f, 0, t);
}

void warning(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    dl->AddTriangleFilled({x + s * 0.5f, y + s * 0.08f}, {x + s * 0.96f, y + s * 0.9f},
        {x + s * 0.04f, y + s * 0.9f}, col);
    const ImU32 ink = rgba(0.08f, 0.08f, 0.08f, 1.f);
    dl->AddLine({x + s * 0.5f, y + s * 0.36f}, {x + s * 0.5f, y + s * 0.62f}, ink, std::max(1.f, s / 9.f));
    dl->AddCircleFilled({x + s * 0.5f, y + s * 0.76f}, s * 0.06f, ink);
}

void error(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    dl->AddCircleFilled({x + s / 2.f, y + s / 2.f}, s * 0.44f, col);
    const ImU32 ink = rgba(1.f, 1.f, 1.f, 1.f);
    const float t = std::max(1.f, s / 8.f);
    dl->AddLine({x + s * 0.34f, y + s * 0.34f}, {x + s * 0.66f, y + s * 0.66f}, ink, t);
    dl->AddLine({x + s * 0.66f, y + s * 0.34f}, {x + s * 0.34f, y + s * 0.66f}, ink, t);
}

void info(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    dl->AddCircle({x + s / 2.f, y + s / 2.f}, s * 0.42f, col, 16, std::max(1.f, s / 10.f));
    dl->AddLine({x + s * 0.5f, y + s * 0.44f}, {x + s * 0.5f, y + s * 0.74f}, col, std::max(1.f, s / 8.f));
    dl->AddCircleFilled({x + s * 0.5f, y + s * 0.3f}, s * 0.06f, col);
}

void play(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    dl->AddTriangleFilled({x + s * 0.24f, y + s * 0.14f}, {x + s * 0.86f, y + s * 0.5f},
        {x + s * 0.24f, y + s * 0.86f}, col);
}

void stop(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    dl->AddRectFilled({x + s * 0.2f, y + s * 0.2f}, {x + s * 0.8f, y + s * 0.8f}, col, s * 0.08f);
}

void pencil(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    const float t = std::max(1.f, s / 9.f);
    dl->AddLine({x + s * 0.2f, y + s * 0.8f}, {x + s * 0.78f, y + s * 0.22f}, col, t * 1.6f);
    dl->AddTriangleFilled({x + s * 0.12f, y + s * 0.88f}, {x + s * 0.18f, y + s * 0.66f},
        {x + s * 0.34f, y + s * 0.82f}, col);
}

void plus(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    const float t = std::max(1.f, s / 8.f);
    dl->AddLine({x + s * 0.5f, y + s * 0.18f}, {x + s * 0.5f, y + s * 0.82f}, col, t);
    dl->AddLine({x + s * 0.18f, y + s * 0.5f}, {x + s * 0.82f, y + s * 0.5f}, col, t);
}

void cross(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    const float t = std::max(1.f, s / 9.f);
    dl->AddLine({x + s * 0.25f, y + s * 0.25f}, {x + s * 0.75f, y + s * 0.75f}, col, t);
    dl->AddLine({x + s * 0.75f, y + s * 0.25f}, {x + s * 0.25f, y + s * 0.75f}, col, t);
}

void reset(ImDrawList* dl, float x, float y, float s, ImU32 col) {
    const float t = std::max(1.f, s / 8.f);
    dl->AddBezierCubic({x + s * 0.78f, y + s * 0.64f}, {x + s * 0.78f, y + s * 0.2f}, {x + s * 0.3f, y + s * 0.16f},
        {x + s * 0.24f, y + s * 0.5f}, col, t, 10);
    dl->AddTriangleFilled({x + s * 0.06f, y + s * 0.44f}, {x + s * 0.42f, y + s * 0.44f},
        {x + s * 0.24f, y + s * 0.72f}, col);
}

void chevron(ImDrawList* dl, float x, float y, float s, ImU32 col, bool open) {
    const float t = std::max(1.f, s / 8.f);
    if (open) {
        dl->AddLine({x + s * 0.25f, y + s * 0.38f}, {x + s * 0.5f, y + s * 0.64f}, col, t);
        dl->AddLine({x + s * 0.5f, y + s * 0.64f}, {x + s * 0.75f, y + s * 0.38f}, col, t);
    } else {
        dl->AddLine({x + s * 0.38f, y + s * 0.25f}, {x + s * 0.64f, y + s * 0.5f}, col, t);
        dl->AddLine({x + s * 0.64f, y + s * 0.5f}, {x + s * 0.38f, y + s * 0.75f}, col, t);
    }
}

void direction(ImDrawList* dl, std::string_view dir, float x, float y, float s, ImU32 col) {
    const float t = std::max(1.f, s / 8.f);
    const float cx = x + s / 2.f;
    const float cy = y + s / 2.f;
    const float a = s * 0.34f;
    if (dir == "row") {
        arrow(dl, cx - a, cy, cx + a, cy, col, t, s);
    } else if (dir == "row-reverse") {
        arrow(dl, cx + a, cy, cx - a, cy, col, t, s);
    } else if (dir == "column-reverse") {
        arrow(dl, cx, cy + a, cx, cy - a, col, t, s);
    } else {
        arrow(dl, cx, cy - a, cx, cy + a, col, t, s);
    }
}

void justify(ImDrawList* dl, std::string_view keyword, bool horizontal, float x, float y, float s, ImU32 col) {
    float pos[2];
    const float bar = s * 0.16f;
    if (keyword == "center") {
        pos[0] = 0.32f;
        pos[1] = 0.52f;
    } else if (keyword == "flex-end") {
        pos[0] = 0.56f;
        pos[1] = 0.76f;
    } else if (keyword == "space-between") {
        pos[0] = 0.1f;
        pos[1] = 0.74f;
    } else if (keyword == "space-around") {
        pos[0] = 0.2f;
        pos[1] = 0.64f;
    } else if (keyword == "space-evenly") {
        pos[0] = 0.26f;
        pos[1] = 0.58f;
    } else {
        pos[0] = 0.1f;
        pos[1] = 0.3f;
    }
    const ImU32 dim = with_alpha(col, 0.35f);
    if (horizontal) {
        dl->AddLine({x + s * 0.06f, y + s * 0.1f}, {x + s * 0.06f, y + s * 0.9f}, dim, 1.f);
        dl->AddLine({x + s * 0.94f, y + s * 0.1f}, {x + s * 0.94f, y + s * 0.9f}, dim, 1.f);
        for (float p : pos) {
            dl->AddRectFilled({x + s * p, y + s * 0.26f}, {x + s * p + bar, y + s * 0.74f}, col, 1.f);
        }
    } else {
        dl->AddLine({x + s * 0.1f, y + s * 0.06f}, {x + s * 0.9f, y + s * 0.06f}, dim, 1.f);
        dl->AddLine({x + s * 0.1f, y + s * 0.94f}, {x + s * 0.9f, y + s * 0.94f}, dim, 1.f);
        for (float p : pos) {
            dl->AddRectFilled({x + s * 0.26f, y + s * p}, {x + s * 0.74f, y + s * p + bar}, col, 1.f);
        }
    }
}

void align(ImDrawList* dl, std::string_view keyword, bool horizontal_main, float x, float y, float s, ImU32 col) {
    const ImU32 dim = with_alpha(col, 0.35f);
    // cross axis is vertical when the main axis is horizontal
    float a0;
    float a1;
    if (keyword == "center") {
        a0 = 0.3f;
        a1 = 0.7f;
    } else if (keyword == "flex-end") {
        a0 = 0.5f;
        a1 = 0.9f;
    } else if (keyword == "stretch") {
        a0 = 0.1f;
        a1 = 0.9f;
    } else if (keyword == "baseline") {
        a0 = 0.24f;
        a1 = 0.62f;
    } else {
        a0 = 0.1f;
        a1 = 0.5f;
    }
    if (horizontal_main) {
        dl->AddLine({x + s * 0.08f, y + s * 0.06f}, {x + s * 0.92f, y + s * 0.06f}, dim, 1.f);
        dl->AddLine({x + s * 0.08f, y + s * 0.94f}, {x + s * 0.92f, y + s * 0.94f}, dim, 1.f);
        dl->AddRectFilled({x + s * 0.2f, y + s * a0}, {x + s * 0.4f, y + s * a1}, col, 1.f);
        dl->AddRectFilled({x + s * 0.56f, y + s * std::min(a0 + 0.08f, a1 - 0.1f)},
            {x + s * 0.76f, y + s * a1}, col, 1.f);
        if (keyword == "baseline") {
            dl->AddLine({x + s * 0.12f, y + s * 0.62f}, {x + s * 0.88f, y + s * 0.62f}, col, 1.f);
        }
    } else {
        dl->AddLine({x + s * 0.06f, y + s * 0.08f}, {x + s * 0.06f, y + s * 0.92f}, dim, 1.f);
        dl->AddLine({x + s * 0.94f, y + s * 0.08f}, {x + s * 0.94f, y + s * 0.92f}, dim, 1.f);
        dl->AddRectFilled({x + s * a0, y + s * 0.2f}, {x + s * a1, y + s * 0.4f}, col, 1.f);
        dl->AddRectFilled({x + s * a0, y + s * 0.56f},
            {x + s * std::max(a1 - 0.08f, a0 + 0.1f), y + s * 0.76f}, col, 1.f);
    }
}

void align_op(ImDrawList* dl, std::string_view op, float x, float y, float s, ImU32 col) {
    const ImU32 dim = with_alpha(col, 0.55f);
    const float t = std::max(1.f, s / 12.f);
    if (op == "LEFT") {
        dl->AddLine({x + s * 0.12f, y + s * 0.08f}, {x + s * 0.12f, y + s * 0.92f}, col, t * 1.4f);
        dl->AddRectFilled({x + s * 0.2f, y + s * 0.2f}, {x + s * 0.86f, y + s * 0.42f}, col, 1.f);
        dl->AddRectFilled({x + s * 0.2f, y + s * 0.58f}, {x + s * 0.6f, y + s * 0.8f}, dim, 1.f);
    } else if (op == "CENTER_X") {
        dl->AddLine({x + s * 0.5f, y + s * 0.06f}, {x + s * 0.5f, y + s * 0.94f}, col, t * 1.4f);
        dl->AddRectFilled({x + s * 0.16f, y + s * 0.2f}, {x + s * 0.84f, y + s * 0.42f}, col, 1.f);
        dl->AddRectFilled({x + s * 0.3f, y + s * 0.58f}, {x + s * 0.7f, y + s * 0.8f}, dim, 1.f);
    } else if (op == "RIGHT") {
        dl->AddLine({x + s * 0.88f, y + s * 0.08f}, {x + s * 0.88f, y + s * 0.92f}, col, t * 1.4f);
        dl->AddRectFilled({x + s * 0.14f, y + s * 0.2f}, {x + s * 0.8f, y + s * 0.42f}, col, 1.f);
        dl->AddRectFilled({x + s * 0.4f, y + s * 0.58f}, {x + s * 0.8f, y + s * 0.8f}, dim, 1.f);
    } else if (op == "TOP") {
        dl->AddLine({x + s * 0.08f, y + s * 0.12f}, {x + s * 0.92f, y + s * 0.12f}, col, t * 1.4f);
        dl->AddRectFilled({x + s * 0.2f, y + s * 0.2f}, {x + s * 0.42f, y + s * 0.86f}, col, 1.f);
        dl->AddRectFilled({x + s * 0.58f, y + s * 0.2f}, {x + s * 0.8f, y + s * 0.6f}, dim, 1.f);
    } else if (op == "CENTER_Y") {
        dl->AddLine({x + s * 0.06f, y + s * 0.5f}, {x + s * 0.94f, y + s * 0.5f}, col, t * 1.4f);
        dl->AddRectFilled({x + s * 0.2f, y + s * 0.16f}, {x + s * 0.42f, y + s * 0.84f}, col, 1.f);
        dl->AddRectFilled({x + s * 0.58f, y + s * 0.3f}, {x + s * 0.8f, y + s * 0.7f}, dim, 1.f);
    } else if (op == "BOTTOM") {
        dl->AddLine({x + s * 0.08f, y + s * 0.88f}, {x + s * 0.92f, y + s * 0.88f}, col, t * 1.4f);
        dl->AddRectFilled({x + s * 0.2f, y + s * 0.14f}, {x + s * 0.42f, y + s * 0.8f}, col, 1.f);
        dl->AddRectFilled({x + s * 0.58f, y + s * 0.4f}, {x + s * 0.8f, y + s * 0.8f}, dim, 1.f);
    } else if (op == "DISTRIBUTE_X") {
        for (int i = 0; i < 3; ++i) {
            const float xx = x + s * (0.1f + static_cast<float>(i) * 0.32f);
            dl->AddRectFilled({xx, y + s * 0.26f}, {xx + s * 0.16f, y + s * 0.74f}, i == 1 ? col : dim, 1.f);
        }
    } else {
        for (int i = 0; i < 3; ++i) {
            const float yy = y + s * (0.1f + static_cast<float>(i) * 0.32f);
            dl->AddRectFilled({x + s * 0.26f, yy}, {x + s * 0.74f, yy + s * 0.16f}, i == 1 ? col : dim, 1.f);
        }
    }
}

void arrow(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float t, float s) {
    dl->AddLine({x0, y0}, {x1, y1}, col, t);
    float dx = x1 - x0;
    float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-3f) {
        return;
    }
    dx /= len;
    dy /= len;
    const float h = s * 0.22f;
    dl->AddTriangleFilled({x1 + dx * 1.5f, y1 + dy * 1.5f},
        {x1 - dx * h - dy * h * 0.7f, y1 - dy * h + dx * h * 0.7f},
        {x1 - dx * h + dy * h * 0.7f, y1 - dy * h - dx * h * 0.7f}, col);
}

void dashed_rect(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float t) {
    dashed(dl, x0, y0, x1, y0, col, t, 4.f, 3.f);
    dashed(dl, x1, y0, x1, y1, col, t, 4.f, 3.f);
    dashed(dl, x1, y1, x0, y1, col, t, 4.f, 3.f);
    dashed(dl, x0, y1, x0, y0, col, t, 4.f, 3.f);
}

void dashed(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float t, float dash, float gap) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.5f) {
        return;
    }
    const float ux = dx / len;
    const float uy = dy / len;
    for (float d = 0.f; d < len; d += dash + gap) {
        const float e = std::min(len, d + dash);
        dl->AddLine({x0 + ux * d, y0 + uy * d}, {x0 + ux * e, y0 + uy * e}, col, t);
    }
}

void hatch(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float spacing) {
    if (x1 - x0 < 1.f || y1 - y0 < 1.f) {
        return;
    }
    dl->PushClipRect({x0, y0}, {x1, y1}, true);
    const float h = y1 - y0;
    for (float x = x0 - h; x < x1; x += spacing) {
        dl->AddLine({x, y1}, {x + h, y0}, col, 1.f);
    }
    dl->PopClipRect();
}

ImU32 rgba(float r, float g, float b, float a) {
    return ImGui::ColorConvertFloat4ToU32({r, g, b, a});
}

ImU32 with_alpha(ImU32 col, float alpha) {
    const ImU32 a = (col >> 24) & 0xFF;
    const ImU32 na = static_cast<ImU32>(std::lround(static_cast<float>(a) * std::max(0.f, std::min(1.f, alpha))));
    return (col & 0x00FFFFFF) | (na << 24);
}

}  // namespace mason::editor::glyphs
