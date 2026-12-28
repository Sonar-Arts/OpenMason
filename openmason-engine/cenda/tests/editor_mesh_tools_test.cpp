#include "editor_mesh_test.hpp"

#include "model/mesh_tools.hpp"
#include "view/gizmo.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace mesh_test {

namespace {

using Vec2 = std::array<float, 2>;
using Vec4 = std::array<float, 4>;

Vec4 transform4(const Mat4& m, const Vec4& v) {
    Vec4 out{};
    for (std::size_t r = 0; r < 4; ++r) out[r] = m[r] * v[0] + (m[r + 4] * v[1] + (m[r + 8] * v[2] + m[r + 12] * v[3]));
    return out;
}
std::optional<Vec2> screen(const Eye& eye, const Mat4& placed, const Vec3& point) {
    const Mat4 mvp = product(product(eye.projection, eye.view), placed);
    const Vec4 clip = transform4(mvp, {point[0], point[1], point[2], 1});
    if (clip[3] <= 0) return std::nullopt;
    const float x = clip[0] / clip[3], y = clip[1] / clip[3];
    return Vec2{(x + 1) * 0.5f * eye.width, (1 - y) * 0.5f * eye.height};
}
MeshTool::Input input_at(const Eye& eye, const Mat4& placed, const Vec3& point) {
    MeshTool::Input in;
    in.eye = eye;
    in.placed = placed;
    const auto p = screen(eye, placed, point);
    CHECK(p.has_value());
    if (p) {
        in.x = (*p)[0];
        in.y = (*p)[1];
    }
    return in;
}
Vec3 position(const MeshDocument& d, std::int32_t vertex) {
    const auto xyz = d.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    if (vertex < 0 || static_cast<std::size_t>(vertex) >= xyz.size() / 3) return {};
    const std::size_t v = static_cast<std::size_t>(vertex);
    return {xyz[v * 3], xyz[v * 3 + 1], xyz[v * 3 + 2]};
}
std::vector<float> all_positions(const MeshDocument& d) {
    const auto xyz = d.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    return {xyz.begin(), xyz.end()};
}
bool near(float a, float b, float epsilon = 1e-4f) { return std::abs(a - b) <= epsilon; }
bool near(const Vec3& a, const Vec3& b, float epsilon = 1e-4f) {
    return near(a[0], b[0], epsilon) && near(a[1], b[1], epsilon) && near(a[2], b[2], epsilon);
}
Vec3 minus(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 unit(const Vec3& v) {
    const float length = static_cast<float>(std::sqrt(static_cast<double>(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])));
    return length > 0 ? Vec3{v[0] / length, v[1] / length, v[2] / length} : Vec3{};
}
int dominant_axis(const Vec3& normal) {
    int axis = 0;
    for (int i = 1; i < 3; ++i) {
        if (std::abs(normal[static_cast<std::size_t>(i)]) > std::abs(normal[static_cast<std::size_t>(axis)])) axis = i;
    }
    return axis;
}
Vec3 plane_normal(const Eye& eye) {
    const Vec3 camera = unit({-eye.view[2], -eye.view[6], -eye.view[10]});
    const Vec3 absolute{std::abs(camera[0]), std::abs(camera[1]), std::abs(camera[2])};
    if (absolute[0] > absolute[1] && absolute[0] > absolute[2]) return {1, 0, 0};
    if (absolute[1] > absolute[2]) return {0, 1, 0};
    return {0, 0, 1};
}
Vec3 shifted_on_plane(const Vec3& point, const Vec3& normal, float first, float second) {
    std::array<int, 2> axes{};
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(normal[static_cast<std::size_t>(i)]) < 0.5f) axes[static_cast<std::size_t>(n++)] = i;
    }
    Vec3 out = point;
    out[static_cast<std::size_t>(axes[0])] += first;
    out[static_cast<std::size_t>(axes[1])] += second;
    return out;
}
std::int32_t neighbour_on_plane(const MeshDocument& d, std::int32_t from, const Vec3& normal) {
    const auto xyz = d.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    const Vec3 origin = position(d, from);
    const int axis = dominant_axis(normal);
    std::int32_t best = -1;
    float best_distance = 1000;
    for (std::size_t v = 0; v < xyz.size() / 3; ++v) {
        const std::int32_t id = static_cast<std::int32_t>(v);
        if (id == from) continue;
        const Vec3 p{xyz[v * 3], xyz[v * 3 + 1], xyz[v * 3 + 2]};
        const Vec3 delta = minus(p, origin);
        if (std::abs(delta[static_cast<std::size_t>(axis)]) > 1e-4f) continue;
        const float distance = delta[0] * delta[0] + delta[1] * delta[1] + delta[2] * delta[2];
        if (distance > 1e-8f && distance < best_distance) {
            best_distance = distance;
            best = id;
        }
    }
    return best;
}
std::optional<std::vector<std::int32_t>> face_loop(const MeshDocument& d, std::int32_t face) {
    if (face < 0) return std::nullopt;
    const auto slots = d.derived<std::int32_t>(CO_MESH_A_FACE_SLOTS);
    const std::size_t id = static_cast<std::size_t>(face);
    if (id >= slots.size() || slots[id] < 0) return std::nullopt;
    const std::size_t slot = static_cast<std::size_t>(slots[id]);
    const auto offsets = d.derived<std::int32_t>(CO_MESH_A_LOOP_OFFSETS);
    const auto loops = d.derived<std::int32_t>(CO_MESH_A_LOOP_VERTICES);
    if (slot + 1 >= offsets.size()) return std::nullopt;
    const std::int32_t first = offsets[slot], last = offsets[slot + 1];
    if (first < 0 || last < first || static_cast<std::size_t>(last) > loops.size()) return std::nullopt;
    std::vector<std::int32_t> out;
    for (std::int32_t i = first; i < last; ++i) out.push_back(loops[static_cast<std::size_t>(i)]);
    return out;
}
Vec3 loop_center(const MeshDocument& d, const std::vector<std::int32_t>& loop) {
    Vec3 sum{};
    for (const std::int32_t vertex : loop) {
        const Vec3 p = position(d, vertex);
        for (std::size_t k = 0; k < 3; ++k) sum[k] += p[k];
    }
    for (float& v : sum) v /= static_cast<float>(loop.size());
    return sum;
}
std::int32_t edge_between(const MeshDocument& d, std::int32_t a, std::int32_t b) {
    const auto edges = d.derived<std::int32_t>(CO_MESH_A_EDGE_VERTICES);
    for (std::size_t e = 0; e + 1 < edges.size(); e += 2) {
        if ((edges[e] == a && edges[e + 1] == b) || (edges[e] == b && edges[e + 1] == a)) return static_cast<std::int32_t>(e / 2);
    }
    return -1;
}
std::int32_t edge_ends(const MeshDocument& d, std::int32_t edge, EdgeEnds& ends) {
    const auto edges = d.derived<std::int32_t>(CO_MESH_A_EDGE_VERTICES);
    if (edge < 0 || static_cast<std::size_t>(edge) * 2 + 1 >= edges.size()) return -1;
    ends = {edges[static_cast<std::size_t>(edge) * 2], edges[static_cast<std::size_t>(edge) * 2 + 1]};
    return 0;
}
MeshTool::Input input_on_edge(const Eye& eye, const Mat4& placed, const MeshDocument& d, std::int32_t edge) {
    MeshTool::Input in;
    in.eye = eye;
    in.placed = placed;
    in.edge = edge;
    EdgeEnds ends{};
    if (edge_ends(d, edge, ends) != 0) {
        CHECK(false);
        return in;
    }
    const auto a = screen(eye, placed, position(d, ends[0])), b = screen(eye, placed, position(d, ends[1]));
    CHECK(a.has_value() && b.has_value());
    if (a && b) {
        in.x = ((*a)[0] + (*b)[0]) * 0.5f;
        in.y = ((*a)[1] + (*b)[1]) * 0.5f;
    }
    return in;
}
std::int32_t face_with_normal(const MeshDocument& d, int axis, float sign) {
    const auto ids = d.derived<std::int32_t>(CO_MESH_A_FACE_IDS);
    const auto normals = d.derived<float>(CO_MESH_A_FACE_NORMALS);
    for (const std::int32_t id : ids) {
        if (id < 0 || static_cast<std::size_t>(id) >= normals.size() / 3) continue;
        if (normals[static_cast<std::size_t>(id) * 3 + static_cast<std::size_t>(axis)] * sign > 0.9f) return id;
    }
    return -1;
}
void move_part(MeshDocument& d, std::int32_t part, float x) {
    d.edit("Move other", [&](MeshDocument::Edit& e) {
        med_part p{};
        e.check(med_part_at(e.model(), part, &p));
        std::array<float, 12> transform{};
        for (std::size_t k = 0; k < 3; ++k) {
            transform[k] = p.origin[k];
            transform[3 + k] = p.position[k];
            transform[6 + k] = p.rotation[k];
            transform[9 + k] = p.scale[k];
        }
        transform[3] = x;
        e.check(med_parts_transform(e.model(), &part, transform.data(), 1, e.change()));
    });
}

void grab_tests(const Eye& eye) {
    const Mat4 placed = identity();
    {
        const auto d = cubes(2);
        const auto before = all_positions(*d);
        const std::int32_t from = vertex_at(*d, {0.5f, 0.5f, 0.5f});
        CHECK(from >= 0);
        if (from < 0) return;
        const Vec3 normal = plane_normal(eye);
        const Vec3 target = shifted_on_plane(position(*d, from), normal, 0.23f, 0.17f);
        auto tool = grab_tool(*d, {from}, false, input_at(eye, placed, position(*d, from)));
        CHECK(tool != nullptr);
        if (tool) {
            tool->move(input_at(eye, placed, target));
            CHECK(near(position(*d, from), target, 1e-3f));
            tool->cancel();
            CHECK(all_positions(*d) == before);
            CHECK(!d->history().can_undo());
        }
    }
    {
        const auto d = cubes(2);
        const std::int32_t from = vertex_at(*d, {0.5f, 0.5f, 0.5f});
        if (from < 0) {
            CHECK(false);
            return;
        }
        const Vec3 normal = plane_normal(eye);
        const Vec3 target = shifted_on_plane(position(*d, from), normal, 0.23f, 0.17f);
        MeshTool::Input start = input_at(eye, placed, position(*d, from));
        MeshTool::Input move = input_at(eye, placed, target);
        start.snap = move.snap = 0.5f;
        auto tool = grab_tool(*d, {from}, false, start);
        CHECK(tool != nullptr);
        if (tool) {
            tool->move(move);
            const Vec3 original{0.5f, 0.5f, 0.5f};
            const Vec3 actual = minus(position(*d, from), original);
            for (std::size_t k = 0; k < 3; ++k) CHECK(near(actual[k] / 0.5f, std::round(actual[k] / 0.5f), 1e-3f));
            tool->cancel();
        }
    }
    {
        const auto d = cubes(2);
        const auto before = all_positions(*d);
        const std::int32_t from = vertex_at(*d, {0.5f, 0.5f, 0.5f});
        if (from < 0) {
            CHECK(false);
            return;
        }
        auto tool = grab_tool(*d, {from}, false, input_at(eye, placed, position(*d, from)));
        CHECK(tool != nullptr);
        if (tool) {
            CHECK(tool->confirm(input_at(eye, placed, position(*d, from))));
            CHECK(all_positions(*d) == before);
            CHECK(!d->history().can_undo());
        }
    }
    {
        const auto d = cubes(2);
        const auto before = all_positions(*d);
        const std::int32_t from = vertex_at(*d, {0.5f, 0.5f, 0.5f});
        if (from < 0) {
            CHECK(false);
            return;
        }
        const Vec3 normal = plane_normal(eye);
        const std::int32_t to = neighbour_on_plane(*d, from, normal);
        CHECK(to >= 0);
        if (to < 0) return;
        auto tool = grab_tool(*d, {from}, true, input_at(eye, placed, position(*d, from)));
        CHECK(tool != nullptr);
        if (tool) {
            tool->move(input_at(eye, placed, position(*d, to)));
            CHECK(tool->confirm(input_at(eye, placed, position(*d, to))));
            CHECK(d->history().undo_label() == "Move + Merge Vertices");
            CHECK(d->history().undo());
            CHECK(all_positions(*d) == before);
        }
    }
    {
        const auto d = cubes(2);
        Transform placement;
        placement.position = {0.5f, -0.5f, -3};
        placement.scale = {2, 2, 2};
        const Mat4 moved = matrix_of(placement);
        const std::int32_t from = vertex_at(*d, {0.5f, 0.5f, 0.5f});
        if (from < 0) {
            CHECK(false);
            return;
        }
        const Vec3 normal = plane_normal(eye);
        const Vec3 target = shifted_on_plane(position(*d, from), normal, 0.2f, 0.1f);
        auto tool = grab_tool(*d, {from}, false, input_at(eye, moved, position(*d, from)));
        CHECK(tool != nullptr);
        if (tool) {
            tool->move(input_at(eye, moved, target));
            CHECK(near(position(*d, from), target, 1e-3f));
            CHECK(tool->confirm(input_at(eye, moved, target)));
        }
    }
    {
        const auto d = cubes(2);
        const std::int32_t from = vertex_at(*d, {0.5f, 0.5f, 0.5f});
        if (from < 0) {
            CHECK(false);
            return;
        }
        const Vec3 normal = plane_normal(eye);
        const Vec3 target = shifted_on_plane(position(*d, from), normal, 0.2f, 0.1f);
        auto tool = grab_tool(*d, {from}, false, input_at(eye, placed, position(*d, from)));
        CHECK(tool != nullptr);
        if (tool) {
            tool->move(input_at(eye, placed, target));
            CHECK(tool->confirm(input_at(eye, placed, target)));
            move_part(*d, 1, 7);
            CHECK(vertex_at(*d, target) >= 0);
        }
    }
}

void scale_tests(const Eye& eye) {
    const Mat4 placed = identity();
    for (int minimum = 0; minimum < 2; ++minimum) {
        const auto d = cubes(1);
        const auto before = all_positions(*d);
        const std::int32_t a = vertex_at(*d, {-0.5f, -0.5f, -0.5f});
        const std::int32_t b = vertex_at(*d, {0.5f, -0.5f, -0.5f});
        CHECK(a >= 0 && b >= 0);
        if (a < 0 || b < 0) return;
        const Vec3 pa = position(*d, a), pb = position(*d, b);
        const Vec3 pivot{(pa[0] + pb[0]) * 0.5f, (pa[1] + pb[1]) * 0.5f, (pa[2] + pb[2]) * 0.5f};
        const auto screen_pivot = screen(eye, placed, pivot);
        CHECK(screen_pivot.has_value());
        if (!screen_pivot) return;
        MeshTool::Input in;
        in.eye = eye;
        in.placed = placed;
        in.x = (*screen_pivot)[0] + (minimum == 0 ? 50 : 2);
        in.y = (*screen_pivot)[1];
        auto tool = scale_tool(*d, {a, b}, in);
        CHECK(tool != nullptr);
        if (!tool) continue;
        MeshTool::Input move = in;
        move.x = (*screen_pivot)[0] + (minimum == 0 ? 100 : 16);
        tool->move(move);
        const Vec3 expected_a{pivot[0] + (pa[0] - pivot[0]) * 2, pivot[1] + (pa[1] - pivot[1]) * 2, pivot[2] + (pa[2] - pivot[2]) * 2};
        const Vec3 expected_b{pivot[0] + (pb[0] - pivot[0]) * 2, pivot[1] + (pb[1] - pivot[1]) * 2, pivot[2] + (pb[2] - pivot[2]) * 2};
        CHECK(near(position(*d, a), expected_a, 1e-3f));
        CHECK(near(position(*d, b), expected_b, 1e-3f));
        CHECK(tool->confirm(move));
        CHECK(d->history().undo_label() == "Scale");
        CHECK(d->history().undo());
        CHECK(all_positions(*d) == before);
    }
}

void face_tests() {
    const Eye flat{identity(), identity(), 200, 100};
    const Mat4 placed = identity();
    for (int kind = 0; kind < 2; ++kind) {
        const auto d = cubes(2);
        const std::int32_t face = face_with_normal(*d, 0, 1);
        CHECK(face >= 0);
        if (face < 0) return;
        const auto loop = face_loop(*d, face);
        CHECK(loop.has_value() && loop->size() == 4);
        if (!loop || loop->size() != 4) return;
        const Vec3 center = loop_center(*d, *loop);
        const auto middle = screen(flat, placed, center);
        CHECK(middle.has_value());
        if (!middle) return;
        MeshTool::Input in;
        in.eye = flat;
        in.placed = placed;
        in.snap = 0.3f;
        in.x = (*middle)[0] + (kind == 0 ? 50 : 0);
        in.y = (*middle)[1];
        auto tool = kind == 0 ? inset_tool(*d, {face}, in) : extrude_tool(*d, {face}, in);
        CHECK(tool != nullptr);
        if (!tool) continue;
        MeshTool::Input move = in;
        move.x = (*middle)[0] + (kind == 0 ? 30 : 20);
        tool->move(move);
        CHECK(tool->lines.size() == loop->size() * 2);
        CHECK(tool->says == (kind == 0 ? "Inset 0.200" : "Extrude 0.200"));
        CHECK(tool->confirm(move));
        CHECK(d->state()->faces == 16);
        CHECK(d->history().undo_label() == (kind == 0 ? "Inset Faces" : "Extrude Faces"));
        CHECK(tool->chosen.size() == 1);
        if (!tool->chosen.empty()) CHECK(face_loop(*d, tool->chosen.front()).has_value());
        if (kind == 1 && !tool->chosen.empty()) {
            const auto moved_loop = face_loop(*d, tool->chosen.front());
            CHECK(moved_loop.has_value());
            if (moved_loop) {
                const Vec3 moved = loop_center(*d, *moved_loop);
                CHECK(near(moved, Vec3{center[0] + 0.2f, center[1], center[2]}, 0.002f));
            }
        }
    }
    {
        const auto d = cubes(2);
        const std::int32_t face = face_with_normal(*d, 0, 1);
        if (face < 0) {
            CHECK(false);
            return;
        }
        const auto loop = face_loop(*d, face);
        if (!loop) return;
        const auto middle = screen(flat, placed, loop_center(*d, *loop));
        if (!middle) return;
        MeshTool::Input in;
        in.eye = flat;
        in.placed = placed;
        in.x = (*middle)[0];
        in.y = (*middle)[1];
        auto tool = extrude_tool(*d, {face}, in);
        CHECK(tool != nullptr);
        if (tool) {
            CHECK(tool->confirm(in));
            CHECK(d->state()->faces == 12);
            CHECK(!d->history().can_undo());
        }
    }
}

void knife_tests(const Eye& eye) {
    const Mat4 placed = identity();
    {
        const auto d = cubes(2);
        const auto loop = face_loop(*d, 0);
        CHECK(loop.has_value() && loop->size() == 4);
        if (!loop || loop->size() != 4) return;
        const std::int32_t first = edge_between(*d, (*loop)[0], (*loop)[1]);
        const std::int32_t second = edge_between(*d, (*loop)[2], (*loop)[3]);
        auto tool = knife_tool(*d);
        CHECK(tool != nullptr);
        if (!tool) return;
        CHECK(!tool->confirm(input_on_edge(eye, placed, *d, first)));
        CHECK(!tool->confirm(input_on_edge(eye, placed, *d, second)));
        CHECK(d->state()->faces == 13);
        CHECK(d->history().undo_label() == "Knife Cut");
        CHECK(d->history().undo());
        CHECK(d->state()->faces == 12);
        tool->cancel();
    }
    {
        const auto d = cubes(2);
        const auto a = face_loop(*d, 0), b = face_loop(*d, 6);
        if (!a || !b || a->size() != 4 || b->size() != 4) {
            CHECK(false);
            return;
        }
        auto tool = knife_tool(*d);
        CHECK(tool != nullptr);
        if (!tool) return;
        CHECK(!tool->confirm(input_on_edge(eye, placed, *d, edge_between(*d, (*a)[0], (*a)[1]))));
        CHECK(!tool->confirm(input_on_edge(eye, placed, *d, edge_between(*d, (*b)[0], (*b)[1]))));
        CHECK(d->state()->faces == 12);
        CHECK(!tool->says.empty());
        tool->cancel();
    }
    {
        const auto d = cubes(2);
        auto tool = knife_tool(*d);
        CHECK(tool != nullptr);
        if (!tool) return;
        for (int cut = 0; cut < 2; ++cut) {
            const auto state = d->state();
            const std::int32_t face = cut == 0 ? 0 : (state->parts.size() > 1 ? state->parts[1].face_start : 6);
            const auto loop = face_loop(*d, face);
            if (!loop || loop->size() != 4) {
                CHECK(false);
                return;
            }
            CHECK(!tool->confirm(input_on_edge(eye, placed, *d, edge_between(*d, (*loop)[0], (*loop)[1]))));
            CHECK(!tool->confirm(input_on_edge(eye, placed, *d, edge_between(*d, (*loop)[2], (*loop)[3]))));
        }
        CHECK(d->state()->faces == 14);
        CHECK(d->history().undo());
        CHECK(d->state()->faces == 13);
        CHECK(d->history().undo());
        CHECK(d->state()->faces == 12);
        tool->cancel();
    }
}

void moment_tests(const Eye& eye) {
    const Mat4 placed = identity();
    {
        const auto d = cubes(1);
        const auto loop = face_loop(*d, 0);
        if (!loop || loop->size() != 4) {
            CHECK(false);
            return;
        }
        const auto before = all_positions(*d);
        CHECK(put_vertex(*d, input_on_edge(eye, placed, *d, edge_between(*d, (*loop)[0], (*loop)[1]))));
        CHECK(d->history().undo_label() == "Insert Vertex");
        CHECK(d->history().undo());
        CHECK(all_positions(*d) == before);
    }
    {
        const auto d = cubes(1);
        const auto loop = face_loop(*d, 0);
        if (!loop || loop->size() != 4) {
            CHECK(false);
            return;
        }
        const auto before = all_positions(*d);
        CHECK(split_edges(*d, {{{(*loop)[0], (*loop)[1]}}, {{(*loop)[2], (*loop)[3]}}}, 0.5f));
        CHECK(d->history().undo_label() == "Subdivide Edges");
        CHECK(d->history().undo());
        CHECK(all_positions(*d) == before);
        CHECK(!split_edges(*d, {{{999, 1000}}}, 0.5f));
        CHECK(!d->history().can_undo());
    }
    {
        const auto d = cubes(1);
        const auto loop = face_loop(*d, 0);
        if (!loop || loop->size() != 4) {
            CHECK(false);
            return;
        }
        CHECK(join_vertices(*d, (*loop)[0], (*loop)[2]));
        CHECK(d->state()->faces == 7);
        CHECK(d->history().undo_label() == "Insert Edge");
        CHECK(d->history().undo());
        const std::string label = d->history().undo_label();
        CHECK(!join_vertices(*d, (*loop)[0], (*loop)[1]));
        CHECK(d->history().undo_label() == label);
    }
    {
        const auto d = cubes(1);
        const auto loop = face_loop(*d, 0);
        if (!loop || loop->size() != 4) {
            CHECK(false);
            return;
        }
        CHECK(make_face(*d, {(*loop)[0], (*loop)[1], (*loop)[2]}));
        CHECK(d->state()->faces == 7);
        CHECK(d->history().undo_label() == "Create Face");
        CHECK(d->history().undo());
        CHECK(!make_face(*d, {(*loop)[0], (*loop)[1]}));
        CHECK(d->state()->faces == 6);
        CHECK(!d->history().can_undo());
    }
    {
        const auto d = cubes(2);
        CHECK(delete_faces(*d, {1, 0}));
        CHECK(d->state()->faces == 10);
        CHECK(d->history().undo_label() == "Delete Faces");
        CHECK(d->history().undo());
        CHECK(!delete_faces(*d, {999}));
        CHECK(d->state()->faces == 12);
        CHECK(!d->history().can_undo());
    }
    for (int middle = 0; middle < 2; ++middle) {
        const auto d = cubes(1);
        const auto loop = face_loop(*d, 0);
        if (!loop || loop->size() != 4) {
            CHECK(false);
            return;
        }
        const auto before = all_positions(*d);
        CHECK(merge_vertices(*d, {(*loop)[0], (*loop)[1]}, middle == 0 ? MergeAt::last : MergeAt::middle));
        CHECK(d->history().undo_label() == "Merge Vertices");
        CHECK(d->history().undo());
        CHECK(all_positions(*d) == before);
        CHECK(!merge_vertices(*d, {(*loop)[0]}, MergeAt::last));
        CHECK(!d->history().can_undo());
    }
}

void edge_math_tests() {
    const Eye flat{identity(), identity(), 200, 100};
    MeshTool::Input in;
    in.eye = flat;
    in.placed = identity();
    in.x = 150;
    in.y = 50;
    const OnEdge middle = point_on_edge({0, 0, 0}, {1, 0, 0}, in);
    CHECK(near(middle.point, {0.5f, 0, 0}) && near(middle.t, 0.5f));
    in.x = 250;
    CHECK(near(point_on_edge({0, 0, 0}, {1, 0, 0}, in).t, 1.0f));
    in.x = 50;
    CHECK(near(point_on_edge({0, 0, 0}, {1, 0, 0}, in).t, 0.0f));
    in.x = 150;
    in.y = 80;
    CHECK(near(point_on_edge({0, 0, 0}, {1, 0, 0}, in).t, 0.5f));
    in.y = 50;
    in.snap = 0.25f;
    in.x = 151;
    const OnEdge snapped = point_on_edge({0, 0, 0}, {1, 0, 0}, in);
    CHECK(near(snapped.point[0], 0.5f) && near(snapped.t, 0.5f));
    const OnEdge degenerate = point_on_edge({1, 1, 1}, {1, 1, 1}, in);
    CHECK(near(degenerate.t, 0.5f));
}

}  // namespace

void tools() {
    Camera camera;
    camera.set(6, 30, 40, 45);
    const Eye eye{camera.view(), camera.projection(800.0f / 600.0f), 800, 600};
    grab_tests(eye);
    scale_tests(eye);
    face_tests();
    knife_tests(eye);
    moment_tests(eye);
    edge_math_tests();
}

}  // namespace mesh_test
