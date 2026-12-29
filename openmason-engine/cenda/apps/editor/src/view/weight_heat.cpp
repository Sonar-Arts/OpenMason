#include "view/weight_heat.hpp"

#include "core/embedded.hpp"
#include "view/gl.hpp"
#include "view/program.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr int kSides = 64;  // of the brush's circle

void attribute(unsigned buffer, unsigned at, int numbers) {
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glVertexAttribPointer(at, numbers, GL_FLOAT, GL_FALSE, 0, nullptr);
    glEnableVertexAttribArray(at);
}

Vec3 cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec3 unit(const Vec3& v) {
    const float n = std::hypot(v[0], v[1], v[2]);
    return n > 1e-6f ? Vec3{v[0] / n, v[1] / n, v[2] / n} : Vec3{0, 0, 1};
}

// The parts that show, in the order they are drawn: f(place, geometry).
template <typename F>
void each_shown(const MeshDocument& d, F&& f) {
    const auto s = d.state();
    for (std::size_t p = 0; p < s->parts.size(); ++p) {
        med_geometry g{};
        const auto place = static_cast<std::int32_t>(p);
        if (!s->parts[p].visible || med_part_geometry(d.model(), place, &g) != MED_OK || g.vertex_count == 0 || g.index_count == 0) continue;
        f(place, g);
    }
}

}  // namespace

WeightHeat::WeightHeat() {
    program_ = build_program("weights", shader_source("/shaders/editor/weight_heat.vert"), "", shader_source("/shaders/editor/weight_heat.frag"));
    glGenVertexArrays(1, &mesh_);
    glGenBuffers(1, &positions_);
    glGenBuffers(1, &weights_);
    glGenBuffers(1, &indices_);
    glBindVertexArray(mesh_);
    attribute(positions_, 0, 3);
    attribute(weights_, 1, 1);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices_);
    glGenVertexArrays(1, &circle_);
    glGenBuffers(1, &circle_points_);
    glBindVertexArray(circle_);
    attribute(circle_points_, 0, 3);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

WeightHeat::~WeightHeat() {
    glDeleteProgram(program_);
    glDeleteVertexArrays(1, &mesh_);
    glDeleteVertexArrays(1, &circle_);
    for (const unsigned b : {positions_, weights_, indices_, circle_points_}) glDeleteBuffers(1, &b);
}

void WeightHeat::send(unsigned buffer, std::size_t first, std::size_t bytes, const void* data) {
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(first), static_cast<GLsizeiptr>(bytes), data);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    sent_ += bytes;
}

std::vector<float> WeightHeat::weights(const MeshDocument& d) const {
    std::vector<float> out;
    each_shown(d, [&](std::int32_t part, const med_geometry& g) {
        const float* w = nullptr;
        const bool known = !joint_->empty() && med_weights_of(d.model(), part, joint_->c_str()) == g.vertex_count && med_floats(d.model(), &w) == g.vertex_count;
        if (known) out.insert(out.end(), w, w + g.vertex_count);
        else out.insert(out.end(), static_cast<std::size_t>(g.vertex_count), 0.f);
    });
    return out;
}

void WeightHeat::rebuild(const MeshDocument& d) {
    std::vector<float> xyz;
    std::vector<std::uint32_t> indices;
    each_shown(d, [&](std::int32_t part, const med_geometry& g) {
        Mat4 m = identity();
        med_part_world(d.model(), part, m.data());
        const auto first = static_cast<std::uint32_t>(xyz.size() / 3);
        for (std::int32_t v = 0; v < g.vertex_count; ++v) {
            const float* const p = g.positions + v * 3;
            const Vec3 at = transformed(m, {p[0], p[1], p[2]});
            xyz.insert(xyz.end(), at.begin(), at.end());
        }
        for (std::int32_t i = 0; i < g.index_count; ++i) indices.push_back(first + static_cast<std::uint32_t>(g.indices[i]));
    });
    shown_ = weights(d);
    index_count_ = static_cast<int>(indices.size());
    const auto fill = [&](unsigned buffer, const auto& data) {
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.size() * 4), data.data(), GL_DYNAMIC_DRAW);
        sent_ += data.size() * 4;
    };
    fill(positions_, xyz);
    fill(weights_, shown_);
    fill(indices_, indices);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void WeightHeat::send_weights(const MeshDocument& d) {
    std::vector<float> now = weights(d);
    if (now.size() != shown_.size()) return rebuild(d);
    // In runs: a few equal ones between two that changed go along, which is cheaper than another call.
    constexpr std::size_t gap = 64;
    for (std::size_t i = 0; i < now.size();) {
        if (now[i] == shown_[i]) {
            ++i;
            continue;
        }
        std::size_t end = i + 1;
        for (std::size_t k = end; k < now.size() && k < end + gap; ++k) {
            if (now[k] != shown_[k]) end = k + 1;
        }
        send(weights_, i * 4, (end - i) * 4, now.data() + i);
        i = end;
    }
    shown_ = std::move(now);
}

void WeightHeat::follow(const MeshDocument& d, const MeshDocument::Changes& changes, const std::string& joint) {
    constexpr std::int32_t mesh = MED_DERIVED | MED_MOVED | MED_SETTLED | MED_BAKED;
    if (!joint_ || (changes.flags & mesh)) {
        joint_ = joint;
        rebuild(d);
    } else if (*joint_ != joint || (changes.flags & (MED_WEIGHTS | MED_BONES))) {
        joint_ = joint;
        send_weights(d);
    }
}

void WeightHeat::draw(const Mat4& view, const Mat4& projection, const Mat4& placed, const std::optional<Brush>& brush) {
    const Mat4 mvp = product(projection, product(view, placed));
    glUseProgram(program_);
    glUniformMatrix4fv(glGetUniformLocation(program_, "u_mvp"), 1, GL_FALSE, mvp.data());
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    if (index_count_ > 0) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-1, -1);
        glUniform1i(glGetUniformLocation(program_, "u_solid"), 0);
        glBindVertexArray(mesh_);
        glDrawElements(GL_TRIANGLES, index_count_, GL_UNSIGNED_INT, nullptr);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthFunc(GL_LESS);
    }
    if (brush) {
        // A circle that faces the eye.
        const auto back = inverse_affine(product(view, placed));
        const Vec3 eye = back ? Vec3{(*back)[12], (*back)[13], (*back)[14]} : Vec3{};
        const Vec3& c = brush->at;
        const Vec3 normal = unit({eye[0] - c[0], eye[1] - c[1], eye[2] - c[2]});
        const Vec3 u = unit(cross(std::abs(normal[1]) < 0.99f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, normal)), v = unit(cross(normal, u));
        std::vector<Vec3> points;
        for (int i = 0; i < kSides; ++i) {
            const float a = 2 * std::numbers::pi_v<float> * static_cast<float>(i) / kSides;
            const float cos = std::cos(a) * brush->radius, sin = std::sin(a) * brush->radius;
            points.push_back({c[0] + u[0] * cos + v[0] * sin, c[1] + u[1] * cos + v[1] * sin, c[2] + u[2] * cos + v[2] * sin});
        }
        glBindBuffer(GL_ARRAY_BUFFER, circle_points_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(points.size() * sizeof(Vec3)), points.data(), GL_STREAM_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glDisable(GL_DEPTH_TEST);
        glUniform1i(glGetUniformLocation(program_, "u_solid"), 1);
        glUniform4f(glGetUniformLocation(program_, "u_color"), 1, 1, 1, 0.9f);
        glBindVertexArray(circle_);
        glDrawArrays(GL_LINE_LOOP, 0, kSides);
        glEnable(GL_DEPTH_TEST);
    }
    glBindVertexArray(0);
    glUseProgram(0);
}

}  // namespace mason::editor
