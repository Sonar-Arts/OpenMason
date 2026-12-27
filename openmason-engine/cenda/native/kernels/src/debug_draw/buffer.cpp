// Debug-draw buffers (mdd_buffer): shapes in, lines kept. No GL.

#include "buffer.hpp"

#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

using namespace mason::debug_draw;

namespace {

thread_local std::string t_error;

constexpr int32_t kCircleLines = 32;

struct Point {
    double x, y, z;
};

uint32_t packed(const float color[4]) {
    uint32_t out = 0;
    for (int c = 3; c >= 0; c--) {
        out = out << 8 | static_cast<uint32_t>(std::lround(std::clamp(color[c], 0.0F, 1.0F) * 255.0F));
    }
    return out;
}

bool good(const mdd_style* style) {
    if (style == nullptr || !(style->width > 0) || !std::isfinite(style->width) || !(style->seconds >= 0)) return false;
    return std::none_of(style->color, style->color + 4, [](float c) { return std::isnan(c); });
}

// Adds what `fill` writes into the room of `count` lines, all of it or nothing.
template <typename Fill>
int32_t add(mdd_buffer* buffer, int64_t count, const mdd_style* style, Fill fill) {
    if (buffer == nullptr || !good(style)) {
        return fail(MDD_ERR_ARG, "null buffer, or a style without a width, with a negative time or a colour that is no number");
    }
    if (count == 0) return MDD_OK;
    return contained([&] {
        const uint32_t color = packed(style->color);
        const float width = (style->flags & MDD_THROUGH) != 0 ? -style->width : style->width;
        const std::lock_guard lock(buffer->mutex);
        const size_t before = buffer->lines.size();
        if (count > MDD_MAX_LINES - static_cast<int64_t>(before)) return fail(MDD_ERR_FULL, "the buffer is full");
        buffer->lines.resize(before + static_cast<size_t>(count));
        Line* out = buffer->lines.data() + before;
        for (int64_t i = 0; i < count; i++) {
            out[i].color = color;
            out[i].width = width;
            out[i].left = style->seconds;
        }
        fill(out);
        return static_cast<int32_t>(MDD_OK);
    });
}

void set(Line& line, const Point& from, const Point& to) {
    line.from[0] = from.x, line.from[1] = from.y, line.from[2] = from.z;
    line.to[0] = to.x, line.to[1] = to.y, line.to[2] = to.z;
}

// The edges of a box whose corner c is at the low or high end of axis a by bit a of c.
void box_edges(Line* out, const Point corners[8]) {
    for (int from = 0; from < 8; from++) {
        for (int axis = 1; axis < 8; axis <<= 1) {
            if ((from & axis) == 0) set(*out++, corners[from], corners[from | axis]);
        }
    }
}

void circle(Line* out, const double center[3], const Point& u, const Point& v, double radius) {
    const auto at = [&](int32_t i) {
        const double angle = 2 * 3.14159265358979323846 * (i % kCircleLines) / kCircleLines;
        const double a = std::cos(angle) * radius, b = std::sin(angle) * radius;
        return Point{center[0] + u.x * a + v.x * b, center[1] + u.y * a + v.y * b, center[2] + u.z * a + v.z * b};
    };
    for (int32_t i = 0; i < kCircleLines; i++) set(out[i], at(i), at(i + 1));
}

Point cross(const Point& a, const Point& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Point unit(const Point& p) {
    const double length = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    return {p.x / length, p.y / length, p.z / length};
}

// In double: a far plane is lost in a float inverse.
bool inverse(const float m[16], double out[16]) {
    double a[4][8];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            a[r][c] = m[c * 4 + r];
            a[r][c + 4] = r == c ? 1 : 0;
        }
    }
    for (int c = 0; c < 4; c++) {
        int pivot = c;
        for (int r = c + 1; r < 4; r++) {
            if (std::abs(a[r][c]) > std::abs(a[pivot][c])) pivot = r;
        }
        if (!(std::abs(a[pivot][c]) > 0)) return false;
        std::swap(a[pivot], a[c]);
        const double scale = 1 / a[c][c];
        for (double& v : a[c]) v *= scale;
        for (int r = 0; r < 4; r++) {
            if (r == c) continue;
            const double by = a[r][c];
            for (int k = 0; k < 8; k++) a[r][k] -= by * a[c][k];
        }
    }
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) out[c * 4 + r] = a[r][c + 4];
    }
    return true;
}

}  // namespace

int32_t mason::debug_draw::fail(int32_t code, const std::string& text) {
    t_error = text;
    return code;
}

extern "C" {

int32_t mdd_abi_version(void) { return MDD_ABI_VERSION; }
const char* mdd_last_error(void) { return t_error.c_str(); }

mdd_buffer* mdd_buffer_create(void) {
    mdd_buffer* made = new (std::nothrow) mdd_buffer;
    if (made == nullptr) fail(MDD_ERR_MEMORY, "out of memory");
    return made;
}
void mdd_buffer_destroy(mdd_buffer* buffer) { delete buffer; }

int32_t mdd_lines(mdd_buffer* buffer, const double* ends, int32_t lines, const mdd_style* style) {
    if (lines < 0 || (lines > 0 && ends == nullptr)) return fail(MDD_ERR_ARG, "null lines, or fewer than none");
    return add(buffer, lines, style, [&](Line* out) {
        for (int32_t i = 0; i < lines; i++) {
            const double* e = ends + static_cast<size_t>(i) * 6;
            set(out[i], {e[0], e[1], e[2]}, {e[3], e[4], e[5]});
        }
    });
}

int32_t mdd_path(mdd_buffer* buffer, const double* points, int32_t count, int32_t closed, const mdd_style* style) {
    if (count < 0 || (count > 0 && points == nullptr)) return fail(MDD_ERR_ARG, "null points, or fewer than none");
    const int32_t lines = count < 2 ? 0 : count - (closed != 0 ? 0 : 1);
    return add(buffer, lines, style, [&](Line* out) {
        const auto at = [&](int32_t i) {
            const double* p = points + static_cast<size_t>(i % count) * 3;
            return Point{p[0], p[1], p[2]};
        };
        for (int32_t i = 0; i < lines; i++) set(out[i], at(i), at(i + 1));
    });
}

int32_t mdd_points(mdd_buffer* buffer, const double* points, int32_t count, const mdd_style* style) {
    if (count < 0 || (count > 0 && points == nullptr)) return fail(MDD_ERR_ARG, "null points, or fewer than none");
    return add(buffer, count, style, [&](Line* out) {
        for (int32_t i = 0; i < count; i++) {
            const double* p = points + static_cast<size_t>(i) * 3;
            set(out[i], {p[0], p[1], p[2]}, {p[0], p[1], p[2]});
        }
    });
}

int32_t mdd_box(mdd_buffer* buffer, const double low[3], const double high[3], const mdd_style* style) {
    if (low == nullptr || high == nullptr) return fail(MDD_ERR_ARG, "null corner");
    return add(buffer, 12, style, [&](Line* out) {
        Point corners[8];
        for (int c = 0; c < 8; c++) {
            corners[c] = {(c & 1) != 0 ? high[0] : low[0], (c & 2) != 0 ? high[1] : low[1], (c & 4) != 0 ? high[2] : low[2]};
        }
        box_edges(out, corners);
    });
}

int32_t mdd_circle(mdd_buffer* buffer, const double center[3], const float normal[3], double radius, const mdd_style* style) {
    if (center == nullptr || normal == nullptr || !(radius >= 0)) return fail(MDD_ERR_ARG, "null centre or normal, or no radius");
    const double size = std::hypot(normal[0], normal[1], normal[2]);
    if (!(size > 0) || !std::isfinite(size)) return fail(MDD_ERR_ARG, "a circle needs a normal");
    const Point n{normal[0] / size, normal[1] / size, normal[2] / size};
    // Away from the axis nearest to the normal.
    const double x = std::abs(n.x), y = std::abs(n.y), z = std::abs(n.z);
    const Point axis = x <= y && x <= z ? Point{1, 0, 0} : y <= z ? Point{0, 1, 0} : Point{0, 0, 1};
    const Point u = unit(cross(axis, n));
    return add(buffer, kCircleLines, style, [&](Line* out) { circle(out, center, u, cross(n, u), radius); });
}

int32_t mdd_sphere(mdd_buffer* buffer, const double center[3], double radius, const mdd_style* style) {
    if (center == nullptr || !(radius >= 0)) return fail(MDD_ERR_ARG, "null centre, or no radius");
    return add(buffer, kCircleLines * 3, style, [&](Line* out) {
        constexpr Point kX{1, 0, 0}, kY{0, 1, 0}, kZ{0, 0, 1};
        circle(out, center, kX, kZ, radius);
        circle(out + kCircleLines, center, kX, kY, radius);
        circle(out + kCircleLines * 2, center, kY, kZ, radius);
    });
}

int32_t mdd_frustum(mdd_buffer* buffer, const float view_projection[16], const double origin[3], const mdd_style* style) {
    if (view_projection == nullptr || origin == nullptr) return fail(MDD_ERR_ARG, "null matrix or origin");
    double back[16];
    if (!inverse(view_projection, back)) return fail(MDD_ERR_ARG, "the matrix has no inverse");
    Point corners[8];
    for (int c = 0; c < 8; c++) {
        const double clip[3] = {(c & 1) != 0 ? 1.0 : -1.0, (c & 2) != 0 ? 1.0 : -1.0, (c & 4) != 0 ? 1.0 : -1.0};
        double p[4];
        for (int r = 0; r < 4; r++) p[r] = back[r] * clip[0] + back[4 + r] * clip[1] + back[8 + r] * clip[2] + back[12 + r];
        if (!(p[3] > 0)) return fail(MDD_ERR_ARG, "the camera's volume has no end");
        corners[c] = {origin[0] + p[0] / p[3], origin[1] + p[1] / p[3], origin[2] + p[2] / p[3]};
    }
    return add(buffer, 12, style, [&](Line* out) { box_edges(out, corners); });
}

int32_t mdd_model(mdd_buffer* buffer, const mmd_draw* draw, const double origin[3], const mdd_style* style) {
    if (buffer == nullptr || draw == nullptr || origin == nullptr || !good(style)) {
        return fail(MDD_ERR_ARG, "null buffer, draw or origin, or a bad style");
    }
    if (style->seconds != 0) return fail(MDD_ERR_ARG, "a model stays for one frame");
    if (draw->mesh == nullptr || draw->plan == nullptr || draw->joints == nullptr || draw->instances < 1
        || draw->joint_count < 1 || draw->part_words < 0 || draw->weight_count < 0) {
        return fail(MDD_ERR_ARG, "a draw without mesh, plan or joints");
    }
    return contained([&] {
        Model m;
        m.draw = *draw;
        const size_t floats = static_cast<size_t>(draw->instances) * static_cast<size_t>(draw->joint_count) * 16;
        m.joints.assign(draw->joints, draw->joints + floats);
        if (draw->weights != nullptr) m.weights.assign(draw->weights, draw->weights + draw->weight_count);
        if (draw->parts != nullptr) m.parts.assign(draw->parts, draw->parts + draw->part_words);
        for (int i = 0; i < 16; i++) m.model[i] = draw->model != nullptr ? draw->model[i] : (i % 5 == 0 ? 1.0F : 0.0F);
        std::copy_n(origin, 3, m.origin);
        std::copy_n(style->color, 4, m.color);
        m.through = (style->flags & MDD_THROUGH) != 0;
        const std::lock_guard lock(buffer->mutex);
        buffer->models.push_back(std::move(m));
        return static_cast<int32_t>(MDD_OK);
    });
}

int32_t mdd_advance(mdd_buffer* buffer, float seconds) {
    if (buffer == nullptr || !(seconds >= 0)) return fail(MDD_ERR_ARG, "null buffer, or time running backwards");
    const std::lock_guard lock(buffer->mutex);
    buffer->models.clear();
    const auto shown = buffer->lines.begin() + static_cast<std::ptrdiff_t>(buffer->shown);
    const auto kept = std::remove_if(buffer->lines.begin(), shown, [&](Line& line) {
        line.left -= seconds;
        return !(line.left > 0);
    });
    buffer->lines.erase(kept, shown);
    buffer->shown = 0;
    return MDD_OK;
}

int32_t mdd_clear(mdd_buffer* buffer) {
    if (buffer == nullptr) return fail(MDD_ERR_ARG, "null buffer");
    const std::lock_guard lock(buffer->mutex);
    buffer->lines.clear();
    buffer->models.clear();
    buffer->shown = 0;
    return MDD_OK;
}

int32_t mdd_count(const mdd_buffer* buffer, int32_t* lines, int32_t* models) {
    if (buffer == nullptr) return fail(MDD_ERR_ARG, "null buffer");
    const std::lock_guard lock(buffer->mutex);
    if (lines != nullptr) *lines = static_cast<int32_t>(buffer->lines.size());
    if (models != nullptr) *models = static_cast<int32_t>(buffer->models.size());
    return MDD_OK;
}

}  // extern "C"
