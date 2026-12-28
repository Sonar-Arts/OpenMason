#include "model/mesh_tools.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace mason::editor {

namespace {

using Vec2 = std::array<float, 2>;
using Vec4 = std::array<float, 4>;

constexpr float kFar = std::numeric_limits<float>::infinity();
constexpr float kMinPixelsPerUnit = 1e-3f;
constexpr float kMinConfirmAmount = 1e-5f;
constexpr float kMinScaleDistance = 8.0f;

Vec3 add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 mul(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + (a[1] * b[1] + a[2] * b[2]); }
float length_squared(const Vec3& a) { return dot(a, a); }
float length_of(const Vec3& a) { return static_cast<float>(std::sqrt(static_cast<double>(length_squared(a)))); }
Vec3 normalized(const Vec3& a) {
    const float length = length_of(a);
    return length > 0 ? mul(a, 1.0f / length) : Vec3{};
}
Vec3 along(const Vec3& from, const Vec3& direction, float t) {
    return {from[0] + direction[0] * t, from[1] + direction[1] * t, from[2] + direction[2] * t};
}
Vec3 on_line(const Vec3& a, const Vec3& b, float t) {
    const float u = 1.0f - t;
    return {a[0] * u + b[0] * t, a[1] * u + b[1] * t, a[2] * u + b[2] * t};
}
float pixel_distance(const Vec2& a, const Vec2& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1];
    return static_cast<float>(std::sqrt(static_cast<double>(dx * dx + dy * dy)));
}
float snap_float(float value, float step) {
    // Java's Math.round(float), including its treatment of negative halves.
    return step > 0 ? static_cast<float>(std::floor(static_cast<double>(value / step) + 0.5)) * step : value;
}
Vec3 snap_vector(const Vec3& value, float step) {
    return {snap_float(value[0], step), snap_float(value[1], step), snap_float(value[2], step)};
}

Vec4 transform4(const Mat4& m, const Vec4& v) {
    Vec4 out{};
    for (std::size_t r = 0; r < 4; ++r) out[r] = m[r] * v[0] + (m[r + 4] * v[1] + (m[r + 8] * v[2] + m[r + 12] * v[3]));
    return out;
}
Mat4 mvp_of(const MeshTool::Input& in) { return product(product(in.eye.projection, in.eye.view), in.placed); }
Vec3 transform_point(const Mat4& m, const Vec3& p) {
    const Vec4 v = transform4(m, {p[0], p[1], p[2], 1.0f});
    return {v[0], v[1], v[2]};
}

// placed is the editor's TRS matrix. Inverting its linear part also transforms directions, as JOML's w=0 transform does.
std::optional<Mat4> inverse_affine(const Mat4& m) {
    const float a = m[0], b = m[4], c = m[8];
    const float d = m[1], e = m[5], f = m[9];
    const float g = m[2], h = m[6], i = m[10];
    const float determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (determinant == 0.0f || !std::isfinite(determinant)) return std::nullopt;
    const float inverse = 1.0f / determinant;
    Mat4 out{};
    out[0] = (e * i - f * h) * inverse;
    out[4] = (c * h - b * i) * inverse;
    out[8] = (b * f - c * e) * inverse;
    out[1] = (f * g - d * i) * inverse;
    out[5] = (a * i - c * g) * inverse;
    out[9] = (c * d - a * f) * inverse;
    out[2] = (d * h - e * g) * inverse;
    out[6] = (b * g - a * h) * inverse;
    out[10] = (a * e - b * d) * inverse;
    out[12] = -(out[0] * m[12] + (out[4] * m[13] + out[8] * m[14]));
    out[13] = -(out[1] * m[12] + (out[5] * m[13] + out[9] * m[14]));
    out[14] = -(out[2] * m[12] + (out[6] * m[13] + out[10] * m[14]));
    out[15] = 1.0f;
    return out;
}
std::optional<Vec3> model_delta(const Mat4& placed, const Vec3& world) {
    const auto inverse = inverse_affine(placed);
    if (!inverse) return std::nullopt;
    const Vec4 v = transform4(*inverse, {world[0], world[1], world[2], 0.0f});
    return Vec3{v[0], v[1], v[2]};
}

std::optional<Vec2> project(const Eye& eye, const Mat4& mvp, const Vec3& point) {
    const Vec4 clip = transform4(mvp, {point[0], point[1], point[2], 1.0f});
    if (clip[3] <= 0.0f) return std::nullopt;
    const float x = clip[0] / clip[3], y = clip[1] / clip[3];
    return Vec2{(x + 1.0f) * 0.5f * eye.width, (1.0f - y) * 0.5f * eye.height};
}
bool valid_eye(const Eye& eye) { return eye.width > 0 && eye.height > 0; }

Mat4 inverse_rigid(const Mat4& m) {
    const auto moved = [&](std::size_t c) { return -(m[c] * m[12] + (m[c + 1] * m[13] + m[c + 2] * m[14])); };
    return {m[0], m[4], m[8], 0, m[1], m[5], m[9], 0, m[2], m[6], m[10], 0, moved(0), moved(4), moved(8), 1};
}
Vec3 camera_direction(const Mat4& view) {
    const Mat4 inverse = inverse_rigid(view);
    return normalized({-inverse[8], -inverse[9], -inverse[10]});
}
Vec3 optimal_plane(const Vec3& camera) {
    const Vec3 absolute{std::abs(camera[0]), std::abs(camera[1]), std::abs(camera[2])};
    if (absolute[0] > absolute[1] && absolute[0] > absolute[2]) return {1, 0, 0};
    if (absolute[1] > absolute[2]) return {0, 1, 0};
    return {0, 0, 1};
}
float ray_plane_time(const Ray& ray, const Vec3& point, const Vec3& normal) {
    const float denominator = dot(normal, ray.direction);
    if (std::abs(denominator) < 0.0001f) return kFar;
    const float t = dot(sub(point, ray.origin), normal) / denominator;
    return t >= 0 ? t : kFar;
}
Vec3 intersect_plane(const Eye& eye, const Ray& ray, const Vec3& point, const Vec3& normal, const Vec3& fallback) {
    float t = ray_plane_time(ray, point, normal);
    if (!std::isfinite(t) || t < 0) return fallback;
    Vec3 intersection = along(ray.origin, ray.direction, t);
    const Vec3 camera = camera_direction(eye.view);
    if (std::abs(dot(normal, camera)) < 0.1f) {
        // TranslationHandlerBase's nearly-parallel fallback is the XY plane.
        t = ray_plane_time(ray, point, {0, 0, 1});
        if (std::isfinite(t) && t >= 0) intersection = along(ray.origin, ray.direction, t);
    }
    return intersection;
}

bool vertex_position(const MeshDocument& d, std::int32_t id, Vec3& out) {
    if (id < 0) return false;
    const auto xyz = d.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    const std::size_t v = static_cast<std::size_t>(id);
    if (v >= xyz.size() / 3) return false;
    out = {xyz[v * 3], xyz[v * 3 + 1], xyz[v * 3 + 2]};
    return true;
}

struct PositionBatch {
    PositionBatch(std::vector<std::int32_t> ids_in, std::vector<Vec3> original_in)
        : ids(std::move(ids_in)), original(std::move(original_in)), current(original), xyz(original.size() * 3) {}
    std::vector<std::int32_t> ids;
    std::vector<Vec3> original, current;
    std::vector<float> xyz;
};

std::optional<PositionBatch> read_batch(const MeshDocument& d, const std::vector<std::int32_t>& wanted) {
    std::vector<std::int32_t> ids;
    std::vector<Vec3> original;
    std::vector<bool> taken(d.derived<float>(CO_MESH_A_VERTEX_POSITIONS).size() / 3);
    for (const std::int32_t id : wanted) {
        Vec3 point{};
        if (!vertex_position(d, id, point) || taken[static_cast<std::size_t>(id)]) continue;
        taken[static_cast<std::size_t>(id)] = true;
        ids.push_back(id);
        original.push_back(point);
    }
    if (ids.empty()) return std::nullopt;
    return PositionBatch(std::move(ids), std::move(original));
}

void push_positions(MeshDocument::Edit& e, PositionBatch& batch, const std::vector<Vec3>& positions) {
    for (std::size_t i = 0; i < positions.size(); ++i) {
        for (std::size_t k = 0; k < 3; ++k) batch.xyz[i * 3 + k] = positions[i][k];
    }
    e.check(med_move_vertices(e.model(), batch.ids.data(), batch.xyz.data(), static_cast<std::int32_t>(batch.ids.size()), e.change()));
}
void push_current(MeshDocument& d, PositionBatch& batch) {
    d.go_on([&](MeshDocument::Edit& e) { push_positions(e, batch, batch.current); });
}
bool effective_movement(const MeshDocument& d, const PositionBatch& batch) {
    for (std::size_t i = 0; i < batch.ids.size(); ++i) {
        Vec3 now{};
        if (vertex_position(d, batch.ids[i], now) && now != batch.original[i]) return true;
    }
    return false;
}
int commit_drag(MeshDocument& d, const PositionBatch& batch, bool drops) {
    int merged = 0;
    d.go_on([&](MeshDocument::Edit& e) {
        e.check(med_commit(e.model(), e.change()));
        e.check(med_parts_take_vertices(e.model(), batch.ids.data(), static_cast<std::int32_t>(batch.ids.size())));
        if (drops) merged = e.check(med_merge_coincident(e.model(), batch.ids.data(), static_cast<std::int32_t>(batch.ids.size()), e.change()));
    });
    return merged;
}

Vec3 centroid(const std::vector<Vec3>& points) {
    Vec3 sum{};
    for (const Vec3& p : points) sum = add(sum, p);
    return mul(sum, 1.0f / static_cast<float>(points.size()));
}
Vec3 newell_normal(const std::vector<Vec3>& loop) {
    Vec3 n{};
    if (loop.size() < 3) return n;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const Vec3& current = loop[i];
        const Vec3& next = loop[(i + 1) % loop.size()];
        n[0] += (current[1] - next[1]) * (current[2] + next[2]);
        n[1] += (current[2] - next[2]) * (current[0] + next[0]);
        n[2] += (current[0] - next[0]) * (current[1] + next[1]);
    }
    return length_squared(n) < 1e-12f ? Vec3{} : normalized(n);
}

struct FaceInfo {
    std::int32_t id;
    std::vector<Vec3> loop;
    Vec3 center, normal;
};
std::optional<FaceInfo> read_face(const MeshDocument& d, std::int32_t id) {
    if (id < 0) return std::nullopt;
    const auto slots = d.derived<std::int32_t>(CO_MESH_A_FACE_SLOTS);
    const std::size_t face = static_cast<std::size_t>(id);
    if (face >= slots.size() || slots[face] < 0) return std::nullopt;
    const std::size_t slot = static_cast<std::size_t>(slots[face]);
    const auto offsets = d.derived<std::int32_t>(CO_MESH_A_LOOP_OFFSETS);
    const auto loops = d.derived<std::int32_t>(CO_MESH_A_LOOP_VERTICES);
    if (slot + 1 >= offsets.size()) return std::nullopt;
    const std::int32_t first = offsets[slot], last = offsets[slot + 1];
    if (first < 0 || last < first || static_cast<std::size_t>(last) > loops.size()) return std::nullopt;
    FaceInfo out{id, {}, {}, {}};
    for (std::int32_t i = first; i < last; ++i) {
        const std::int32_t vertex = loops[static_cast<std::size_t>(i)];
        Vec3 point{};
        if (!vertex_position(d, vertex, point)) return std::nullopt;
        out.loop.push_back(point);
    }
    if (out.loop.size() < 3) return std::nullopt;
    out.center = centroid(out.loop);
    out.normal = newell_normal(out.loop);
    return FaceInfo(std::move(out));
}
std::optional<std::vector<FaceInfo>> read_faces(const MeshDocument& d, std::vector<std::int32_t> wanted) {
    std::ranges::sort(wanted);
    wanted.erase(std::ranges::unique(wanted).begin(), wanted.end());
    if (wanted.empty()) return std::nullopt;
    std::vector<FaceInfo> out;
    for (const std::int32_t id : wanted) {
        auto face = read_face(d, id);
        if (!face) return std::nullopt;
        out.push_back(std::move(*face));
    }
    return out;
}

float pixels_per_unit(const Eye& eye, const Mat4& mvp, const Vec3& origin, const Vec3& direction) {
    const auto a = project(eye, mvp, origin);
    const auto b = project(eye, mvp, add(origin, direction));
    if (!a || !b) return 0;
    return pixel_distance(*a, *b);
}
std::optional<Vec2> screen_direction(const Eye& eye, const Mat4& mvp, const Vec3& origin, const Vec3& direction) {
    const auto a = project(eye, mvp, origin);
    const auto b = project(eye, mvp, add(origin, direction));
    if (!a || !b) return std::nullopt;
    const Vec2 delta{(*b)[0] - (*a)[0], (*b)[1] - (*a)[1]};
    const float length = static_cast<float>(std::sqrt(static_cast<double>(delta[0] * delta[0] + delta[1] * delta[1])));
    if (length < kMinPixelsPerUnit) return std::nullopt;
    return Vec2{delta[0] / length, delta[1] / length};
}
float scale_factor(float x, float y, const Vec2& pivot, float reference) {
    const float dx = x - pivot[0], dy = y - pivot[1];
    const float distance = static_cast<float>(std::sqrt(static_cast<double>(dx * dx + dy * dy)));
    return distance / reference;
}
Vec3 scale_about(const Vec3& original, const Vec3& pivot, float factor) {
    return {pivot[0] + (original[0] - pivot[0]) * factor, pivot[1] + (original[1] - pivot[1]) * factor,
            pivot[2] + (original[2] - pivot[2]) * factor};
}
float recompute_t(const Vec3& point, const Vec3& a, const Vec3& b) {
    const float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    const float length = dx * dx + dy * dy + dz * dz;
    if (length < 1e-12f) return 0.5f;
    const float t = ((point[0] - a[0]) * dx + (point[1] - a[1]) * dy + (point[2] - a[2]) * dz) / length;
    return std::clamp(t, 0.0f, 1.0f);
}

struct NoChange {};

struct EdgeInfo {
    EdgeEnds ends;
    Vec3 a, b;
    std::vector<std::int32_t> faces;
};
std::optional<EdgeInfo> edge_info(const MeshDocument& d, std::int32_t id) {
    if (id < 0) return std::nullopt;
    const auto edges = d.derived<std::int32_t>(CO_MESH_A_EDGE_VERTICES);
    const std::size_t edge = static_cast<std::size_t>(id);
    if (edge * 2 + 1 >= edges.size()) return std::nullopt;
    EdgeInfo out{{edges[edge * 2], edges[edge * 2 + 1]}, {}, {}, {}};
    if (!vertex_position(d, out.ends[0], out.a) || !vertex_position(d, out.ends[1], out.b)) return std::nullopt;
    const auto offsets = d.derived<std::int32_t>(CO_MESH_A_EDGE_FACE_OFFSETS);
    const auto faces = d.derived<std::int32_t>(CO_MESH_A_EDGE_FACES);
    if (edge + 1 < offsets.size()) {
        const std::int32_t first = offsets[edge], last = offsets[edge + 1];
        if (first >= 0 && last >= first && static_cast<std::size_t>(last) <= faces.size()) {
            for (std::int32_t i = first; i < last; ++i) out.faces.push_back(faces[static_cast<std::size_t>(i)]);
        }
    }
    return EdgeInfo(std::move(out));
}
bool same_edge(const EdgeEnds& a, const EdgeEnds& b) {
    return (a[0] == b[0] && a[1] == b[1]) || (a[0] == b[1] && a[1] == b[0]);
}
bool shares_face(const std::vector<std::int32_t>& a, const std::vector<std::int32_t>& b) {
    return std::ranges::any_of(a, [&](std::int32_t face) { return std::ranges::find(b, face) != b.end(); });
}

struct Cut {
    EdgeEnds ends;
    OnEdge on;
    std::int32_t existing = -1;
    std::vector<std::int32_t> faces;
};
Cut make_cut(const EdgeInfo& edge, const MeshTool::Input& in) {
    Cut out{edge.ends, point_on_edge(edge.a, edge.b, in), -1, edge.faces};
    if (out.on.t <= 0.001f) {
        out.on = {edge.a, 0};
        out.existing = edge.ends[0];
    } else if (out.on.t >= 0.999f) {
        out.on = {edge.b, 1};
        out.existing = edge.ends[1];
    }
    return out;
}
int32_t split_cut(MeshDocument::Edit& e, const Cut& cut, const char* which) {
    if (cut.existing >= 0) return cut.existing;
    const std::int32_t made = e.check(med_subdivide_edge(e.model(), cut.ends[0], cut.ends[1], cut.on.t, e.change()));
    if (made == MED_NONE || made == 0) throw std::runtime_error(std::string("Could not subdivide the ") + which + " edge");
    return made;
}

class GrabTool final : public MeshTool {
public:
    GrabTool(MeshDocument& d, PositionBatch batch, bool drops, Vec3 plane_point, Vec3 plane_normal, Vec3 initial_hit)
        : d_(d), batch_(std::move(batch)), drops_(drops), plane_point_(plane_point), plane_normal_(plane_normal), initial_hit_(initial_hit) {}

    const char* name() const override { return "Grab"; }
    void move(const Input& in) override {
        if (!active_) return;
        const Vec3 hit = intersect_plane(in.eye, ray_at(in.eye, in.x, in.y), plane_point_, plane_normal_, initial_hit_);
        Vec3 world = sub(hit, initial_hit_);
        if (in.snap > 0) world = snap_vector(world, in.snap);
        const auto delta = model_delta(in.placed, world);
        if (!delta || (last_delta_ && *last_delta_ == *delta)) return;
        last_delta_ = *delta;
        for (std::size_t i = 0; i < batch_.ids.size(); ++i) batch_.current[i] = add(batch_.original[i], *delta);
        push_current(d_, batch_);
    }
    bool confirm(const Input&) override {
        if (!active_) return true;
        try {
            if (!effective_movement(d_, batch_)) {
                d_.cancel();
                active_ = false;
                return true;
            }
            const int merged = commit_drag(d_, batch_, drops_);
            d_.end(merged > 0 ? "Move + Merge Vertices" : "");
            active_ = false;
            return true;
        } catch (...) {
            if (d_.busy()) d_.cancel();
            active_ = false;
            throw;
        }
    }
    void cancel() override {
        if (active_) d_.cancel();
        active_ = false;
        lines.clear();
        points.clear();
        chosen.clear();
        says.clear();
    }

private:
    MeshDocument& d_;
    PositionBatch batch_;
    bool drops_;
    Vec3 plane_point_, plane_normal_, initial_hit_;
    std::optional<Vec3> last_delta_;
    bool active_ = true;
};

class ScaleTool final : public MeshTool {
public:
    ScaleTool(MeshDocument& d, PositionBatch batch, Vec3 pivot, Vec2 pivot_screen, float reference)
        : d_(d), batch_(std::move(batch)), pivot_(pivot), pivot_screen_(pivot_screen), reference_(reference) {}

    const char* name() const override { return "Scale"; }
    void move(const Input& in) override {
        if (!active_) return;
        const float factor = scale_factor(in.x, in.y, pivot_screen_, reference_);
        if (last_factor_ && *last_factor_ == factor) return;
        last_factor_ = factor;
        for (std::size_t i = 0; i < batch_.ids.size(); ++i) batch_.current[i] = scale_about(batch_.original[i], pivot_, factor);
        push_current(d_, batch_);
    }
    bool confirm(const Input&) override {
        if (!active_) return true;
        try {
            if (!effective_movement(d_, batch_)) {
                d_.cancel();
                active_ = false;
                return true;
            }
            commit_drag(d_, batch_, false);
            d_.end();
            active_ = false;
            return true;
        } catch (...) {
            if (d_.busy()) d_.cancel();
            active_ = false;
            throw;
        }
    }
    void cancel() override {
        if (active_) d_.cancel();
        active_ = false;
        lines.clear();
        points.clear();
        chosen.clear();
        says.clear();
    }

private:
    MeshDocument& d_;
    PositionBatch batch_;
    Vec3 pivot_;
    Vec2 pivot_screen_;
    float reference_;
    std::optional<float> last_factor_;
    bool active_ = true;
};

class FaceModalTool final : public MeshTool {
public:
    enum class Kind { inset, extrude };

    FaceModalTool(MeshDocument& d, std::vector<FaceInfo> faces, Kind kind, const Input& in)
        : d_(d), faces_(std::move(faces)), kind_(kind) {
        for (const FaceInfo& face : faces_) ids_.push_back(face.id);
        if (!valid_eye(in.eye) || faces_.empty()) return;
        Vec3 sum{}, average{};
        std::size_t corners = 0;
        for (const FaceInfo& face : faces_) {
            for (const Vec3& point : face.loop) sum = add(sum, point);
            average = add(average, face.normal);
            corners += face.loop.size();
        }
        center_ = mul(sum, 1.0f / static_cast<float>(corners));
        if (length_squared(average) > 1e-12f) average = normalized(average);
        const Mat4 mvp = mvp_of(in);
        const auto screen = project(in.eye, mvp, center_);
        if (!screen) return;
        center_screen_ = *screen;
        ppu_ = pixels_per_unit(in.eye, mvp, center_, average);
        normal_screen_ = screen_direction(in.eye, mvp, center_, average);
        if (ppu_ <= kMinPixelsPerUnit) {
            // A view-aligned normal has no useful probe; use camera right in model space.
            const Mat4 model_view = product(in.eye.view, in.placed);
            Vec3 right{model_view[0], model_view[4], model_view[8]};
            if (length_squared(right) > 1e-12f) right = normalized(right);
            ppu_ = pixels_per_unit(in.eye, mvp, center_, right);
            normal_screen_.reset();
        }
        if (ppu_ <= kMinPixelsPerUnit) return;
        mouse0_ = {in.x, in.y};
        inset_d0_ = pixel_distance(mouse0_, center_screen_);
        valid_ = active_ = true;
        set_amount(0);
    }

    bool valid() const { return valid_; }
    const char* name() const override { return kind_ == Kind::inset ? "Inset" : "Extrude"; }
    void move(const Input& in) override {
        if (!active_) return;
        float next = 0;
        if (kind_ == Kind::inset) {
            if (ppu_ > kMinPixelsPerUnit) next = std::max(0.0f, (inset_d0_ - pixel_distance({in.x, in.y}, center_screen_)) / ppu_);
        } else if (ppu_ > kMinPixelsPerUnit) {
            const float dx = in.x - mouse0_[0], dy = in.y - mouse0_[1];
            next = normal_screen_ ? (dx * (*normal_screen_)[0] + dy * (*normal_screen_)[1]) / ppu_ : -dy / ppu_;
        }
        if (next != amount_) set_amount(next);
    }
    bool confirm(const Input&) override {
        if (!active_) return true;
        if (std::abs(amount_) <= kMinConfirmAmount) {
            cancel();
            return true;
        }
        std::vector<std::int32_t> made;
        const bool changed = d_.edit(label(), [&](MeshDocument::Edit& e) {
            const std::int32_t result = kind_ == Kind::inset
                ? e.check(med_inset_faces(e.model(), ids_.data(), static_cast<std::int32_t>(ids_.size()), amount_, e.change()))
                : e.check(med_extrude_faces(e.model(), ids_.data(), static_cast<std::int32_t>(ids_.size()), amount_, e.change()));
            if (result <= 0) return;
            const std::int32_t* data = nullptr;
            const std::int64_t count = med_results(e.model(), &data);
            if (count <= 0) return;
            const std::size_t total = static_cast<std::size_t>(count);
            std::size_t at = 0;
            while (at < total) {
                if (at + 1 >= total) throw std::runtime_error("Malformed face-operation results");
                const std::int32_t face = data[at++];
                const std::int32_t n = data[at++];
                if (n < 0 || static_cast<std::size_t>(n) > (total - at) / 2) throw std::runtime_error("Malformed face-operation results");
                made.push_back(face);
                at += static_cast<std::size_t>(n) * 2;
            }
        });
        active_ = false;
        lines.clear();
        points.clear();
        if (!changed || made.empty()) {
            chosen.clear();
            if (says.empty()) says = kind_ == Kind::inset ? "Inset failed" : "Extrude failed";
        } else {
            chosen = std::move(made);
        }
        return true;
    }
    void cancel() override {
        if (!active_) return;
        active_ = false;
        lines.clear();
        points.clear();
        chosen.clear();
        says.clear();
    }

private:
    const char* label() const { return kind_ == Kind::inset ? "Inset Faces" : "Extrude Faces"; }
    void set_amount(float amount) {
        amount_ = amount;
        rebuild_preview();
        says = std::format("{}{:.3f}", kind_ == Kind::inset ? "Inset " : "Extrude ", static_cast<double>(amount_));
    }
    void rebuild_preview() {
        lines.clear();
        points.clear();
        std::size_t total = 0, largest = 0;
        for (const FaceInfo& face : faces_) {
            total += face.loop.size() * 2;
            largest = std::max(largest, face.loop.size());
        }
        lines.reserve(total);
        scratch_.resize(largest);
        for (const FaceInfo& face : faces_) {
            const std::size_t n = face.loop.size();
            scratch_.resize(n);
            if (kind_ == Kind::inset) {
                for (std::size_t i = 0; i < n; ++i) {
                    const Vec3 toward = sub(face.center, face.loop[i]);
                    const float distance = length_of(toward);
                    if (distance < 1e-6f) {
                        scratch_[i] = face.loop[i];
                    } else {
                        const float travel = std::min(amount_, distance);
                        scratch_[i] = add(face.loop[i], mul(toward, travel / distance));
                    }
                }
            } else {
                const Vec3 offset = mul(face.normal, amount_);
                for (std::size_t i = 0; i < n; ++i) scratch_[i] = add(face.loop[i], offset);
            }
            for (std::size_t i = 0; i < n; ++i) lines.push_back({scratch_[i], scratch_[(i + 1) % n]});
            for (std::size_t i = 0; i < n; ++i) lines.push_back({face.loop[i], scratch_[i]});
        }
    }

    MeshDocument& d_;
    std::vector<FaceInfo> faces_;
    std::vector<std::int32_t> ids_;
    Kind kind_;
    Vec3 center_{};
    Vec2 center_screen_{}, mouse0_{};
    std::optional<Vec2> normal_screen_;
    float ppu_ = 0, inset_d0_ = 0, amount_ = 0;
    bool valid_ = false, active_ = false;
    std::vector<Vec3> scratch_;
};

class KnifeTool final : public MeshTool {
public:
    explicit KnifeTool(MeshDocument& d) : d_(d) {}
    const char* name() const override { return "Knife"; }
    void move(const Input& in) override {
        if (!active_) return;
        lines.clear();
        points.clear();
        if (have_first_) points.push_back(first_.on.point);
        const auto edge = edge_info(d_, in.edge);
        if (!edge) {
            says = "Choose an edge";
            return;
        }
        const Cut current = make_cut(*edge, in);
        if (!have_first_) {
            points.push_back(current.on.point);
            says.clear();
            return;
        }
        if (same_edge(first_.ends, current.ends) || !shares_face(first_.faces, current.faces)) {
            says = "Choose another edge that shares a face";
            return;
        }
        points.push_back(current.on.point);
        lines.push_back({first_.on.point, current.on.point});
        says.clear();
    }
    bool confirm(const Input& in) override {
        if (!active_) return true;
        move(in);
        if (!have_first_) {
            const auto edge = edge_info(d_, in.edge);
            if (!edge) {
                says = "Choose an edge";
                return false;
            }
            first_ = make_cut(*edge, in);
            have_first_ = true;
            points.clear();
            points.push_back(first_.on.point);
            lines.clear();
            says.clear();
            return false;
        }
        const auto edge = edge_info(d_, in.edge);
        if (!edge) {
            says = "Choose another edge that shares a face";
            return false;
        }
        const Cut second = make_cut(*edge, in);
        if (same_edge(first_.ends, second.ends) || !shares_face(first_.faces, second.faces)) {
            says = "Choose another edge that shares a face";
            return false;
        }
        try {
            const bool changed = d_.edit("Knife Cut", [&](MeshDocument::Edit& e) {
                const std::int32_t a = split_cut(e, first_, "first");
                const std::int32_t b = split_cut(e, second, "second");
                const std::int32_t split = e.check(med_split_faces(e.model(), a, b, e.change()));
                if (split == MED_NONE || split == 0) throw std::runtime_error("Could not join the cut vertices");
            });
            if (!changed) throw std::runtime_error("Knife Cut changed nothing");
        } catch (const std::exception& e) {
            says = e.what();
            reset_first();
            return false;
        }
        reset_first();
        says.clear();
        return false;
    }
    void cancel() override {
        active_ = false;
        reset_first();
        says.clear();
    }

private:
    void reset_first() {
        have_first_ = false;
        first_ = Cut{};
        lines.clear();
        points.clear();
    }
    MeshDocument& d_;
    bool active_ = true, have_first_ = false;
    Cut first_{};
};

std::unique_ptr<MeshTool> make_face_tool(MeshDocument& d, std::vector<std::int32_t> faces, const MeshTool::Input& in,
                                         FaceModalTool::Kind kind) {
    if (d.busy()) return nullptr;
    auto read = read_faces(d, std::move(faces));
    if (!read) return nullptr;
    auto tool = std::make_unique<FaceModalTool>(d, std::move(*read), kind, in);
    if (!tool->valid()) return nullptr;
    return tool;
}

}  // namespace

std::unique_ptr<MeshTool> grab_tool(MeshDocument& d, std::vector<std::int32_t> vertices, bool drops, const MeshTool::Input& in) {
    if (d.busy() || !valid_eye(in.eye)) return nullptr;
    auto batch = read_batch(d, vertices);
    if (!batch) return nullptr;
    const Vec3 camera = camera_direction(in.eye.view);
    if (length_squared(camera) < 1e-12f) return nullptr;
    const Vec3 normal = optimal_plane(camera);
    // VertexTranslationHandler uses the first selected vertex; edge and face handlers use their midpoint and centroid.
    const Vec3 plane_point = transform_point(in.placed, batch->original.front());
    const Vec3 initial = intersect_plane(in.eye, ray_at(in.eye, in.x, in.y), plane_point, normal, plane_point);
    auto tool = std::make_unique<GrabTool>(d, std::move(*batch), drops, plane_point, normal, initial);
    d.begin("Move Vertices");
    return tool;
}

std::unique_ptr<MeshTool> scale_tool(MeshDocument& d, std::vector<std::int32_t> vertices, const MeshTool::Input& in) {
    if (d.busy() || !valid_eye(in.eye)) return nullptr;
    auto batch = read_batch(d, vertices);
    if (!batch) return nullptr;
    const Vec3 pivot = centroid(batch->original);
    const auto screen = project(in.eye, mvp_of(in), pivot);
    if (!screen) return nullptr;
    const float reference = std::max(pixel_distance({in.x, in.y}, *screen), kMinScaleDistance);
    auto tool = std::make_unique<ScaleTool>(d, std::move(*batch), pivot, *screen, reference);
    d.begin("Scale");
    return tool;
}

std::unique_ptr<MeshTool> inset_tool(MeshDocument& d, std::vector<std::int32_t> faces, const MeshTool::Input& in) {
    return make_face_tool(d, std::move(faces), in, FaceModalTool::Kind::inset);
}
std::unique_ptr<MeshTool> extrude_tool(MeshDocument& d, std::vector<std::int32_t> faces, const MeshTool::Input& in) {
    return make_face_tool(d, std::move(faces), in, FaceModalTool::Kind::extrude);
}
std::unique_ptr<MeshTool> knife_tool(MeshDocument& d) {
    if (d.busy() || d.derived<std::int32_t>(CO_MESH_A_EDGE_VERTICES).empty()) return nullptr;
    return std::make_unique<KnifeTool>(d);
}

OnEdge point_on_edge(const Vec3& a, const Vec3& b, const MeshTool::Input& in) {
    const Mat4 mvp = mvp_of(in);
    const auto screen_a = project(in.eye, mvp, a), screen_b = project(in.eye, mvp, b);
    if (!screen_a || !screen_b) return {a, 0};
    const float dx = (*screen_b)[0] - (*screen_a)[0], dy = (*screen_b)[1] - (*screen_a)[1];
    const float length = dx * dx + dy * dy;
    float t = 0;
    if (length >= 0.0001f) {
        t = ((in.x - (*screen_a)[0]) * dx + (in.y - (*screen_a)[1]) * dy) / length;
        t = std::clamp(t, 0.0f, 1.0f);
    }
    Vec3 point = on_line(a, b, t);
    if (in.snap > 0) {
        point = snap_vector(point, in.snap);
        t = recompute_t(point, a, b);
    }
    return {point, t};
}

bool split_edges(MeshDocument& d, const std::vector<EdgeEnds>& edges, float t) {
    if (edges.empty()) return false;
    bool made = false;
    const bool changed = d.edit("Subdivide Edges", [&](MeshDocument::Edit& e) {
        for (const EdgeEnds& edge : edges) {
            const std::int32_t vertex = e.check(med_subdivide_edge(e.model(), edge[0], edge[1], t, e.change()));
            // A later edge can have disappeared when an earlier edge was split; that one is simply skipped.
            if (vertex >= 0) made = true;
        }
    });
    return made && changed;
}

bool put_vertex(MeshDocument& d, const MeshTool::Input& in) {
    const auto edge = edge_info(d, in.edge);
    if (!edge) return false;
    const OnEdge on = point_on_edge(edge->a, edge->b, in);
    bool made = false;
    return d.edit("Insert Vertex", [&](MeshDocument::Edit& e) {
        const std::int32_t vertex = e.check(med_subdivide_edge(e.model(), edge->ends[0], edge->ends[1], on.t, e.change()));
        if (vertex >= 0) made = true;
    }) && made;
}

bool join_vertices(MeshDocument& d, std::int32_t a, std::int32_t b) {
    if (a == b) return false;
    bool made = false;
    const bool changed = d.edit("Insert Edge", [&](MeshDocument::Edit& e) {
        const std::int32_t split = e.check(med_split_faces(e.model(), a, b, e.change()));
        if (split > 0) made = true;
    });
    return made && changed;
}

bool make_face(MeshDocument& d, const std::vector<std::int32_t>& vertices, std::int32_t material) {
    if (vertices.size() < 3) return false;
    bool made = false;
    const bool changed = d.edit("Create Face", [&](MeshDocument::Edit& e) {
        const std::int32_t face = e.check(med_create_face(e.model(), vertices.data(), static_cast<std::int32_t>(vertices.size()), material, e.change()));
        if (face >= 0) made = true;
    });
    return made && changed;
}

bool delete_faces(MeshDocument& d, const std::vector<std::int32_t>& faces) {
    if (faces.empty()) return false;
    // A later part's face ids move when an earlier part loses faces; delete from the end so the remaining ids stay valid.
    std::vector<std::int32_t> ordered = faces;
    std::ranges::sort(ordered, std::greater());
    ordered.erase(std::ranges::unique(ordered).begin(), ordered.end());
    try {
        return d.edit("Delete Faces", [&](MeshDocument::Edit& e) {
            for (const std::int32_t face : ordered) {
                const std::int32_t result = e.check(med_delete_face(e.model(), face, e.change()));
                if (result == MED_NONE) throw NoChange{};
            }
        });
    } catch (const NoChange&) {
        return false;
    }
}

bool merge_vertices(MeshDocument& d, const std::vector<std::int32_t>& vertices, MergeAt at) {
    if (vertices.size() < 2) return false;
    const std::int32_t keep = vertices.back();
    std::vector<std::int32_t> others(vertices.begin(), vertices.end() - 1);
    std::optional<Vec3> middle;
    if (at == MergeAt::middle) {
        Vec3 sum{};
        for (const std::int32_t vertex : vertices) {
            Vec3 point{};
            if (!vertex_position(d, vertex, point)) return false;
            sum = add(sum, point);
        }
        middle = mul(sum, 1.0f / static_cast<float>(vertices.size()));
    }
    bool made = false;
    try {
        const bool changed = d.edit("Merge Vertices", [&](MeshDocument::Edit& e) {
            if (middle) {
                e.check(med_move_vertices(e.model(), &keep, middle->data(), 1, e.change()));
                e.check(med_commit(e.model(), e.change()));
                e.check(med_parts_take_vertices(e.model(), &keep, 1));
            }
            const std::int32_t merged = e.check(med_merge_vertices(e.model(), keep, others.data(), static_cast<std::int32_t>(others.size()), e.change()));
            if (merged <= 0) throw NoChange{};
            made = true;
        });
        return made && changed;
    } catch (const NoChange&) {
        return false;
    }
}

}  // namespace mason::editor
