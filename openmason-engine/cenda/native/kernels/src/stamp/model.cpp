// A stamp as quads of a world's model.

#include "stamp.hpp"

#include <algorithm>
#include <cmath>

namespace mason::stamp {

namespace {

using Point = std::array<float, 5>;  // x y z u v

bool near(const float a[3], const float b[3], float by) {
    return std::fabs(a[0] - b[0]) < by && std::fabs(a[1] - b[1]) < by && std::fabs(a[2] - b[2]) < by;
}

uint16_t layer_of(const mbs_vertex& v) { return static_cast<uint16_t>(std::max(0L, std::lround(v.layer))); }

// The corners of two triangles that share an edge, in the winding of the first, or false. A model draws its quads as
// (0, 1, 2) (0, 2, 3), so the shared edge is the diagonal 0-2: with the other one a pair that is not flat would fold the
// wrong way.
bool pair_up(const mbs_vertex* a, const mbs_vertex* b, std::array<const mbs_vertex*, 4>& out) {
    if (layer_of(a[0]) != layer_of(b[0])) return false;
    const float *n = a[0].normal, *m = b[0].normal;
    if (!(n[0] * m[0] + n[1] * m[1] + n[2] * m[2] > 0.9999F)) return false;
    int match[3] = {-1, -1, -1};
    int matches = 0;
    for (size_t i = 0; i < 3; i++) {
        for (int j = 0; j < 3 && match[i] < 0; j++) {
            if (near(a[i].position, b[j].position, 1e-5F)) {
                match[i] = j;
                matches++;
            }
        }
    }
    if (matches != 2) return false;
    const size_t alone = match[0] < 0 ? 0 : match[1] < 0 ? 1 : 2;
    int other = -1;
    for (int j = 0; j < 3; j++) {
        if (match[0] != j && match[1] != j && match[2] != j) other = j;
    }
    if (other < 0) return false;
    out = {&a[(alone + 1) % 3], &b[other], &a[(alone + 2) % 3], &a[alone]};
    return true;
}

void append(std::vector<cv_model_quad>& out, const Stamp& stamp, int32_t at, uint8_t cull, const mbs_look& look) {
    const mbs_vertex* v = stamp.first(at);
    const uint32_t count = stamp.count(at);
    for (uint32_t t = 0; t < count;) {
        const mbs_vertex* a = v + t;
        std::array<const mbs_vertex*, 4> corners = {a, a + 1, a + 2, a + 2};
        const bool paired = t + 3 < count && pair_up(a, a + 3, corners);
        cv_model_quad& q = out.emplace_back();
        const bool squashed = look.height != 1.0F && std::fabs(a->normal[1]) < 0.5F;
        for (size_t c = 0; c < 4; c++) {
            const mbs_vertex& from = *corners[c];
            q.pos[c][0] = from.position[0] + 0.5F;
            q.pos[c][1] = (from.position[1] + 0.5F) * look.height;
            q.pos[c][2] = from.position[2] + 0.5F;
            q.uv[c][0] = from.uv[0];
            q.uv[c][1] = squashed ? 1.0F - (1.0F - from.uv[1]) * look.height : from.uv[1];
        }
        std::copy(a->normal, a->normal + 3, q.normal);
        q.texture_layer = layer_of(*a);
        q.cull_face = cull;
        q.flags = static_cast<uint8_t>(look.flags);
        t += paired ? 6 : 3;
    }
}

void open_column(std::vector<cv_model_quad>& quads) {
    bool up = false, down = false;
    for (const cv_model_quad& q : quads) {
        for (const auto& p : q.pos) {
            up |= p[1] > 1.0F + 1e-3F;
            down |= p[1] < -1e-3F;
        }
    }
    for (cv_model_quad& q : quads) {
        if ((up && q.cull_face == kTop) || (down && q.cull_face == kBottom)) q.cull_face = kSides;
    }
}

bool in_range(const cv_model_quad& q) {
    for (const auto& p : q.pos) {
        for (const float v : p) {
            if (!(v >= CV_MODEL_CORNER_MIN && v <= CV_MODEL_CORNER_MAX)) return false;
        }
    }
    return true;
}

// One pass of Sutherland and Hodgman's, against the plane where `axis` is `bound`.
std::vector<Point> clip(const std::vector<Point>& in, size_t axis, float bound, bool low) {
    std::vector<Point> out;
    const auto inside = [&](const Point& p) { return low ? p[axis] >= bound : p[axis] <= bound; };
    for (size_t i = 0; i < in.size(); i++) {
        const Point &at = in[i], &next = in[(i + 1) % in.size()];
        if (inside(at)) out.push_back(at);
        if (inside(at) == inside(next)) continue;
        const float t = (bound - at[axis]) / (next[axis] - at[axis]);
        Point cut{};
        for (size_t k = 0; k < cut.size(); k++) cut[k] = at[k] + (next[k] - at[k]) * t;
        cut[axis] = bound;
        if (out.empty() || !near(out.back().data(), cut.data(), 1e-6F)) out.push_back(cut);
    }
    if (out.size() > 1 && near(out.front().data(), out.back().data(), 1e-6F)) out.pop_back();
    return out;
}

// What is left of a quad inside the range, as quads.
void append_clipped(std::vector<cv_model_quad>& out, const cv_model_quad& q) {
    std::vector<Point> polygon;
    for (size_t c = 0; c < 4; c++) {
        const Point p = {q.pos[c][0], q.pos[c][1], q.pos[c][2], q.uv[c][0], q.uv[c][1]};
        if (polygon.empty() || !near(polygon.back().data(), p.data(), 1e-6F)) polygon.push_back(p);
    }
    for (size_t axis = 0; axis < 3 && polygon.size() >= 3; axis++) {
        polygon = clip(polygon, axis, CV_MODEL_CORNER_MIN, true);
        polygon = clip(polygon, axis, CV_MODEL_CORNER_MAX, false);
    }
    for (size_t i = 1; i + 1 < polygon.size(); i += 2) {
        const Point* corners[4] = {&polygon[0], &polygon[i], &polygon[i + 1], &polygon[std::min(i + 2, polygon.size() - 1)]};
        cv_model_quad part = q;
        for (size_t c = 0; c < 4; c++) {
            for (size_t k = 0; k < 3; k++) {
                part.pos[c][k] = std::clamp((*corners[c])[k], CV_MODEL_CORNER_MIN, CV_MODEL_CORNER_MAX);
            }
            part.uv[c][0] = (*corners[c])[3];
            part.uv[c][1] = (*corners[c])[4];
        }
        out.push_back(part);
    }
}

}  // namespace

std::vector<cv_model_quad> quads(const Stamp& stamp, const mbs_look& look, bool* clipped) {
    std::vector<cv_model_quad> out;
    out.reserve(stamp.vertices.size() / 3);
    const bool never = (look.rules & MBS_NEVER_CULL) != 0;
    constexpr auto kNever = static_cast<uint8_t>(kSides);
    for (int32_t side = 0; side < kSides; side++) {
        const bool open = never || ((look.rules & MBS_OPEN_SIDES) != 0 && (stamp.occludes >> side & 1U) == 0)
                          || (side == kTop && look.height < 1.0F);
        append(out, stamp, bucket(kFlush, side), open ? kNever : static_cast<uint8_t>(side), look);
        if ((look.rules & MBS_FLUSH_ONLY) == 0) append(out, stamp, bucket(kInterior, side), kNever, look);
    }
    if ((look.rules & MBS_FLUSH_ONLY) == 0) {
        for (int32_t at = bucket(kProtruding, 0); at < MBS_BUCKETS; at++) {
            append(out, stamp, at, never ? kNever : static_cast<uint8_t>(at / kSides - kProtruding), look);
        }
    }
    if (look.u_shift != 0.0F) {
        for (cv_model_quad& q : out) {
            for (auto& uv : q.uv) uv[0] += look.u_shift;
        }
    }
    if ((look.rules & MBS_OPEN_COLUMN) != 0) open_column(out);
    const bool fits = std::all_of(out.begin(), out.end(), in_range);
    if (clipped != nullptr) *clipped = !fits;
    if (fits) return out;
    std::vector<cv_model_quad> kept;
    for (const cv_model_quad& q : out) {
        if (in_range(q)) {
            kept.push_back(q);
        } else {
            append_clipped(kept, q);
        }
    }
    return kept;
}

}  // namespace mason::stamp
