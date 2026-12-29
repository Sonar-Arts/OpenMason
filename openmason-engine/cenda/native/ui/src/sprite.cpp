#include "sprite.hpp"

#include <algorithm>
#include <cmath>

namespace mason::ui {

namespace {
constexpr double kNever = std::numeric_limits<double>::infinity();
}  // namespace

// --- Frames -------------------------------------------------------------------------------------------------

FrameTime frame_at(const std::vector<SpriteFrame>& frames, SpriteLoop loop, double time) {
    const std::size_t n = frames.size(), steps = loop == SpriteLoop::kPingPong && n > 1 ? 2 * n - 2 : n;  // 0 1 2 1, 0 1 2 1, ...
    const auto index = [&](std::size_t step) { return step < n ? step : 2 * n - 2 - step; };
    double period = 0;
    for (std::size_t i = 0; i < steps; i++) period += frames[index(i)].duration;
    if (n <= 1 || !(period > 0)) return {};
    const double t = std::max(0.0, time);
    if (loop == SpriteLoop::kOnce && t >= period) return {n - 1, kNever};
    const double cycle = loop == SpriteLoop::kOnce ? 0 : std::floor(t / period) * period, local = t - cycle;
    double end = 0;
    for (std::size_t i = 0; i < steps; i++) {
        end += frames[index(i)].duration;
        if (local < end) return {index(i), loop == SpriteLoop::kOnce && i == steps - 1 ? kNever : cycle + end};
    }
    return {0, cycle + period + frames.front().duration};  // rounding at the very end of a cycle
}

// --- Geometry -----------------------------------------------------------------------------------------------

namespace {

float edge(float v, bool snap) { return snap ? round_half_up(v) : v; }
// Corners and tiles keep whole device pixels per texel from 1 up; below there is no whole mapping.
float texel_scale(float k, bool snap) { return snap && k >= 1 ? round_half_up(k) : k; }

// The largest whole multiple of the source that fits, or whole fraction when not even one does.
float integer_scale(float fit) {
    if (!(fit > 0)) return 0;
    return fit >= 1 ? std::floor(fit) : 1 / static_cast<float>(std::ceil(static_cast<double>(1 / fit) - 1e-6));
}

Rect snapped(const Rect& r, bool snap) {
    const float x = edge(r.x, snap), y = edge(r.y, snap);
    return {x, y, edge(r.right(), snap) - x, edge(r.bottom(), snap) - y};
}

void nine_slice(std::vector<Patch>& out, const Sprite& s, int x, int y, const Rect& to, float kx, float ky, bool snap) {
    const float cx = texel_scale(kx, snap), cy = texel_scale(ky, snap);
    float l = static_cast<float>(s.slice.left) * cx, r = static_cast<float>(s.slice.right) * cx;
    float t = static_cast<float>(s.slice.top) * cy, b = static_cast<float>(s.slice.bottom) * cy;
    // Corners that do not fit shrink together; edges and centre then get no space.
    float fit = 1;
    if (l + r > to.width) fit = std::min(fit, to.width / (l + r));
    if (t + b > to.height) fit = std::min(fit, to.height / (t + b));
    l *= fit, r *= fit, t *= fit, b *= fit;
    const float x3 = edge(to.right(), snap), y3 = edge(to.bottom(), snap);
    const float x1 = std::min(edge(to.x + l, snap), x3), y1 = std::min(edge(to.y + t, snap), y3);
    const float dx[] = {edge(to.x, snap), x1, std::max(edge(to.right() - r, snap), x1), x3};
    const float dy[] = {edge(to.y, snap), y1, std::max(edge(to.bottom() - b, snap), y1), y3};
    const int sx[] = {x, x + s.slice.left, x + s.w - s.slice.right, x + s.w};
    const int sy[] = {y, y + s.slice.top, y + s.h - s.slice.bottom, y + s.h};
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) {
            Patch p{sx[col], sy[row], sx[col + 1] - sx[col], sy[row + 1] - sy[row], {dx[col], dy[row], dx[col + 1] - dx[col], dy[row + 1] - dy[row]}};
            const bool centre = col == 1 && row == 1;
            if (p.sw <= 0 || p.sh <= 0 || p.to.empty() || (centre && s.center == SpriteFill::kHidden)) continue;
            p.tile_x = col == 1 && (centre ? s.center : s.edges) == SpriteFill::kTile;
            p.tile_y = row == 1 && (centre ? s.center : s.edges) == SpriteFill::kTile;
            p.tile_kx = p.tile_x ? cx * fit : p.to.width / static_cast<float>(p.sw);
            p.tile_ky = p.tile_y ? cy * fit : p.to.height / static_cast<float>(p.sh);
            out.push_back(p);
        }
    }
}

}  // namespace

std::vector<Patch> lay_out_sprite(const Sprite& s, int x, int y, ImageScale mode, const Rect& to, float kx, float ky, bool snap) {
    std::vector<Patch> out;
    if (s.w <= 0 || s.h <= 0 || to.empty()) return out;
    const auto w = static_cast<float>(s.w), h = static_cast<float>(s.h);
    if (mode == ImageScale::kNineSlice) {
        nine_slice(out, s, x, y, to, kx, ky, snap);
    } else if (mode == ImageScale::kInteger) {
        const float k = integer_scale(std::min(to.width / w, to.height / h));
        out.push_back({x, y, s.w, s.h, {round_half_up(to.x + (to.width - w * k) * static_cast<float>(s.pivot_x)),
            round_half_up(to.y + (to.height - h * k) * static_cast<float>(s.pivot_y)), w * k, h * k}});
    } else if (mode == ImageScale::kTile) {
        out.push_back({x, y, s.w, s.h, snapped(to, snap), true, true, texel_scale(kx, snap), texel_scale(ky, snap)});
    } else {
        out.push_back({x, y, s.w, s.h, snapped(to, snap)});
    }
    return out;
}

}  // namespace mason::ui
