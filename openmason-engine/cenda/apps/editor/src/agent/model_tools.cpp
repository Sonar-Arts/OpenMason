// Parts and their geometry. Shading is in model_shading.cpp, files in model_file_tools.cpp.
#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/model_desk.hpp"
#include "agent/model_parts.hpp"
#include "agent/model_shading.hpp"
#include "agent/services.hpp"
#include "model/scaffold.hpp"
#include "view/gizmo.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

using Vec = std::array<float, 3>;
constexpr std::string_view kPart = "id_or_name";

float need_float(const Value& args, std::string_view key) { return static_cast<float>(need_number(args, key)); }

// A number that may have come with a fraction.
int need_index(const Value& args, std::string_view key) {
    return static_cast<int>(std::clamp(need_number(args, key), -2147483648.0, 2147483647.0));
}

Value ints(std::span<const std::int32_t> numbers) { return Array(numbers.begin(), numbers.end()); }

Vec sum(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }

std::int32_t shape_named(const std::string& given) {
    const auto all = shape_names();
    const auto at = std::ranges::find(all, lower(stripped(given)));
    if (at == all.end()) throw Refusal("Unknown shape '" + given + "'. Valid shapes: CUBE, PYRAMID, PANE, SPRITE");
    return static_cast<std::int32_t>(at - all.begin());
}

// Which face each triangle of a new part belongs to, as Java's create_part has it: only of shapes that are all quads two make one.
std::vector<std::int32_t> faces_of_shape(std::int32_t shape, std::int32_t triangles) {
    const std::int32_t each = shape == MED_CUBE || shape == MED_SPHERE || shape == MED_TORUS ? 2 : 1;
    std::vector<std::int32_t> out;
    for (std::int32_t t = 0; t < triangles; ++t) out.push_back(t / each);
    return out;
}

// The vertex of the mesh a part's vertex is. Java takes the number in the baked parts for that of a render corner. They are the same while every
// face has corners of its own, in the order of its outline: for blocks, and not for a sphere, or behind one.
std::int32_t vertex_in_mesh(const MeshDocument& d, const PartMesh& p, std::int32_t vertex) {
    const auto corners = d.derived<std::int32_t>(CO_MESH_A_LOOP_VERTICES);
    const auto corner = static_cast<std::size_t>(p.part.vertex_start + vertex);
    if (corner >= corners.size()) throw Refusal("No unique vertex for part-local vertex " + std::to_string(vertex));
    return corners[corner];
}

std::int32_t vertex_in_part(const MeshDocument& d, const PartMesh& p, std::int32_t vertex) {
    const auto from = d.derived<std::int32_t>(CO_MESH_A_VERTEX_CORNER_OFFSETS), corners = d.derived<std::int32_t>(CO_MESH_A_VERTEX_CORNERS);
    const auto v = static_cast<std::size_t>(vertex);
    if (v + 1 >= from.size()) return -1;
    for (std::int32_t i = from[v]; i < from[v + 1]; ++i) {
        const std::int32_t own = corners[static_cast<std::size_t>(i)] - p.part.vertex_start;
        if (own >= 0 && own < p.vertices()) return own;
    }
    return -1;
}

class ModelParts {
public:
    explicit ModelParts(const Services& s) : main_(s.main), desk_(s.models) {}

    Reply list(const Value& args) const {
        const bool detail = flag_or(args, "detail", false);
        const auto filter = text_of(args, "name_filter");
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            Array out;
            for (std::size_t i = 0; i < d->state()->parts.size(); ++i) {
                const PartMesh p = part_mesh(d->model(), i);
                if (!filter || lower(p.name()).contains(lower(*filter))) out.push_back(detail ? part_view(p) : part_row(p));
            }
            return out;
        });
    }

    Reply get(const Value& args) const {
        const std::string name = need_text(args, kPart);
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            return part_view(mesh_of(*d, name));
        });
    }

    Reply inspect(const Value& args) const {
        const std::string name = need_text(args, kPart);
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            const PartMesh p = mesh_of(*d, name);
            Fields out;
            out.add("part", part_view(p));
            if (p.part.has_range) {
                out.add("meshRange", Object{{"vertexStart", p.part.vertex_start}, {"vertexCount", p.part.vertex_count}, {"indexStart", p.part.index_start},
                                            {"indexCount", p.part.index_count}, {"faceStart", p.part.face_start}, {"faceCount", p.part.face_count}});
            }
            if (const Value box = local_box(p.positions()); !box.is_null()) out.add("localBounds", box);
            out.add("transformMatrix", exact(own_matrix(p)));
            if (flag_or(args, "include_vertices", false)) out.add("vertices", exact(p.positions()));
            if (flag_or(args, "include_tex_coords", false) && p.geometry.uvs) out.add("texCoords", exact(p.uvs()));
            if (flag_or(args, "include_indices", false)) out.add("indices", ints(p.indices()));
            if (flag_or(args, "include_face_mapping", false) && p.geometry.triangle_faces) out.add("triangleToFaceId", ints(p.triangle_faces()));
            return out.add("hasGeometry", true);
        });
    }

    Reply create(const Value& args) const {
        const Vec size = vec3_of(args, "size").value_or(Vec{1, 1, 1});
        const std::string wanted = need_text(args, "shape"), name = need_text(args, "name");
        const std::int32_t shape = shape_named(wanted);
        return main_.run([&]() -> Reply {
            if (desk_ && (!desk_->model() || desk_->model()->state()->parts.empty())) desk_->create();
            const auto d = need_model(desk_);
            std::size_t place = 0;
            d->edit("Create Part: " + name, [&](MeshDocument::Edit& e) {
                med_geometry g{};
                e.check(med_shape(shape, size.data(), &g));
                const std::vector<std::int32_t> faces = faces_of_shape(shape, g.triangle_count);
                g.triangle_faces = faces.data();
                g.face_count = faces.back() + 1;
                const std::string id = e.new_id();
                med_part part{};
                part.id = id.c_str();
                part.name = name.c_str();
                part.visible = 1;
                std::ranges::fill(part.scale, 1.f);
                place = static_cast<std::size_t>(e.check(med_part_add(e.model(), &part, &g, e.change())));
            });
            return ack(args, *d, place);
        });
    }

    Reply remove(const Value& args) const {
        std::string id;
        return edit(args, "Delete Part", [&](MeshDocument::Edit& e, const PartMesh& p) {
            id = p.part.id;
            e.check(med_part_remove(e.model(), p.place, e.change()));
        }, [&](const MeshDocument&, std::size_t) -> Reply {
            ModelDesk::Choice c = desk_->choice();
            if (std::erase(c.parts, id) > 0) desk_->choose(c);  // undone, it is there but not chosen
            return true;
        });
    }

    Reply duplicate(const Value& args) const {
        std::size_t made = 0;
        return edit(args, "Duplicate Part",
                    [&](MeshDocument::Edit& e, const PartMesh& p) { made = static_cast<std::size_t>(e.check(med_part_duplicate(e.model(), p.place, e.new_id().c_str(), e.change()))); },
                    [&](const MeshDocument& d, std::size_t) { return ack(args, d, made); });
    }

    Reply rename(const Value& args) const {
        need_text(args, kPart);
        const std::string name = need_text(args, "new_name");
        return edit(args, "Rename Part", [&](MeshDocument::Edit& e, const PartMesh& p) { e.check(med_part_rename(e.model(), p.place, name.c_str())); });
    }

    // In one step, where Java made one of the whole numbers and one of each delta.
    Reply transform(const Value& args) const {
        need_text(args, kPart);
        struct Channel {
            const char *to, *by, *refusal;
            std::size_t at;
            std::optional<Vec> whole = {}, delta = {};
        };
        Channel channels[] = {{"origin", nullptr, nullptr, 0},
                              {"position", "translate", "pass either position (absolute) or translate (delta), not both", 3},
                              {"rotation", "rotate", "pass either rotation (absolute) or rotate (delta), not both", 6},
                              {"scale", "scale_by", "pass either scale (absolute) or scale_by (factors), not both", 9}};
        for (Channel& c : channels) c.whole = vec3_of(args, c.to);
        for (Channel& c : channels) c.delta = c.by ? vec3_of(args, c.by) : std::nullopt;
        for (const Channel& c : channels) {
            if (c.whole && c.delta) throw Refusal(c.refusal);
        }
        if (std::ranges::none_of(channels, [](const Channel& c) { return c.whole || c.delta; })) {
            throw Refusal("pass at least one of origin, position, rotation, scale, translate, rotate, scale_by");
        }
        return edit(args, "Set Part Transform", [&](MeshDocument::Edit& e, const PartMesh& p) {
            std::array<float, 12> placed{};
            const float* const now[] = {p.part.origin, p.part.position, p.part.rotation, p.part.scale};
            for (std::size_t i = 0; i < 12; ++i) placed[i] = now[i / 3][i % 3];
            for (const Channel& c : channels) {
                for (std::size_t i = 0; i < 3; ++i) {
                    float& n = placed[c.at + i];
                    if (c.whole) n = (*c.whole)[i];
                    if (c.delta) n = c.at == 9 ? n * (*c.delta)[i] : n + (*c.delta)[i];
                }
            }
            e.check(med_parts_transform(e.model(), &p.place, placed.data(), 1, e.change()));
        });
    }

    Reply show(const Value& args) const {
        need_text(args, kPart);
        const bool visible = need_flag(args, "visible");
        return edit(args, "Set Part Visibility", [&](MeshDocument::Edit& e, const PartMesh& p) { e.check(med_part_show(e.model(), p.place, visible ? 1 : 0, e.change())); });
    }

    Reply select(const Value& args) const {
        const std::string name = need_text(args, kPart);
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            const auto s = d->state();
            const std::string& id = s->parts[part_named(*s, name)].id;
            ModelDesk::Choice c = desk_->choice();
            if (!flag_or(args, "additive", false)) c = {};
            c.socket.clear();
            if (!std::ranges::contains(c.parts, id)) c.parts.push_back(id);
            desk_->choose(c);
            return true;
        });
    }

    Reply mesh(const Value& args) const {
        const std::string name = need_text(args, kPart);
        std::vector<std::string> sections = texts_of(args, "include");
        if (sections.empty()) sections = {"vertices", "edges", "faces"};
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            Value out = Object{};
            for (const std::string& given : sections) {
                const std::string section = lower(given);
                if (section != "vertices" && section != "edges" && section != "faces") {
                    throw Refusal("unknown include section '" + given + "' — valid: vertices, edges, faces");
                }
                const PartMesh p = mesh_of(*d, name);
                if (section == "vertices") {
                    out.set(section, Object{{"count", p.geometry.vertex_count}, {"positions", exact(p.positions())}});
                } else if (section == "edges") {
                    Array ends;
                    for (const auto& [a, b] : edges_of(p)) ends.push_back(a), ends.push_back(b);
                    out.set(section, Object{{"count", static_cast<int>(ends.size() / 2)}, {"vertexPairs", std::move(ends)}});
                } else {
                    Array faces;
                    for (const auto& [id, vertices] : faces_of(p)) faces.push_back(Object{{"faceId", id}, {"vertices", ints(vertices)}});
                    out.set(section, std::move(faces));
                }
            }
            return out;
        });
    }

    Reply move(const Value& args) const {
        need_text(args, kPart);
        const std::string element = lower(need_text(args, "element"));
        const int index = need_index(args, "index");
        const Vec to = need_vec3(args, "xyz");
        const bool absolute = flag_or(args, "absolute", false);
        if (element != "vertex" && element != "edge" && element != "face") throw Refusal("unknown element '" + element + "' — valid: vertex, edge, face");
        if (absolute && element != "vertex") throw Refusal("absolute=true is only supported for element=vertex, not " + element);
        const char* const label = element == "vertex" ? "Move Vertex" : element == "edge" ? "Move Edge" : "Move Face";
        return edit(args, label, [&](MeshDocument::Edit& e, const PartMesh& p) {
            std::vector<std::pair<std::int32_t, Vec>> moves;  // all from where they are now
            for (const std::int32_t v : vertices_of(p, element, index)) {
                if (v < 0 || v >= p.vertices()) {
                    throw Refusal("Local vertex index out of bounds: " + std::to_string(v) + " (part has " + std::to_string(p.vertices()) + " vertices)");
                }
                const auto at = p.positions().subspan(static_cast<std::size_t>(v) * 3, 3);
                moves.emplace_back(v, absolute ? to : sum({at[0], at[1], at[2]}, to));
            }
            const std::int32_t place = p.place;
            for (const auto& [v, xyz] : moves) e.check(med_part_move_vertex(e.model(), place, v, xyz.data(), e.change()));
        });
    }

    Reply set_geometry(const Value& args) const {
        need_text(args, kPart);
        const auto vertices = floats_of(args, "vertices");
        const auto indices = ints_of(args, "indices");
        const auto given_uvs = floats_of(args, "tex_coords");
        const auto given_faces = ints_of(args, "triangle_to_face_id");
        bool locked = false;
        return edit(args, "Set Part Geometry", [&](MeshDocument::Edit& e, const PartMesh& p) {
            if (!vertices || vertices->size() < 3 || vertices->size() % 3 != 0) throw Refusal("vertices must be a non-empty array with length divisible by 3");
            if (!indices || indices->size() < 3 || indices->size() % 3 != 0) throw Refusal("indices must be a non-empty array with length divisible by 3");
            const std::size_t count = vertices->size() / 3, triangles = indices->size() / 3;
            for (const int i : *indices) {
                if (i < 0 || static_cast<std::size_t>(i) >= count) {
                    throw Refusal("index " + std::to_string(i) + " out of bounds (vertex count " + std::to_string(count) + ")");
                }
            }
            // UVs and faces of another length count as left out.
            const std::vector<float> uvs = given_uvs && given_uvs->size() == count * 2 ? *given_uvs : std::vector<float>(count * 2);
            std::vector<std::int32_t> faces;
            for (std::size_t t = 0; t < triangles; ++t) faces.push_back(static_cast<std::int32_t>(t));
            if (given_faces && given_faces->size() == triangles) faces = *given_faces;
            med_geometry g{};
            g.positions = vertices->data(), g.uvs = uvs.data(), g.indices = indices->data(), g.triangle_faces = faces.data();
            g.vertex_count = static_cast<std::int32_t>(count), g.index_count = static_cast<std::int32_t>(indices->size()), g.triangle_count = static_cast<std::int32_t>(triangles);
            g.face_count = *std::ranges::max_element(faces) + 1;
            locked = p.part.locked != 0;
            if (!locked) e.check(med_part_set_geometry(e.model(), p.place, &g, e.change()));
        }, [&](const MeshDocument& d, std::size_t place) { return locked ? Reply(Value()) : ack(args, d, place); });
    }

    Reply subdivide(const Value& args) const {
        need_text(args, kPart);
        const int edge = need_index(args, "edge_index");
        const float t = need_float(args, "t");
        if (!(t > 0 && t < 1)) throw Refusal("t must be strictly between 0 and 1, got " + java_text(t));
        std::int32_t made = -1;
        return edit(args, "Insert Vertex on Edge", [&](MeshDocument::Edit& e, const PartMesh& p) {
            const MeshDocument& d = *desk_->model();
            const auto [a, b] = edge_of(p, edge);
            const std::int32_t from = vertex_in_mesh(d, p, a), to = vertex_in_mesh(d, p, b);
            made = e.check(med_subdivide_edge(e.model(), from, to, t, e.change()));
            if (made < 0) throw Refusal("Edge subdivision failed for edge " + std::to_string(edge) + " at t=" + java_text(t));
        }, [&](const MeshDocument& d, std::size_t place) -> Reply {
            const PartMesh p = part_mesh(d.model(), place);
            return Object{{"newUniqueVertexId", made}, {"newLocalVertexIndex", vertex_in_part(d, p, made)}, {"part", part_view(p)}};
        });
    }

    Reply scale_faces(const Value& args) const {
        need_text(args, kPart);
        const std::vector<int> faces = need_ints(args, "local_face_ids");
        const float factor = need_float(args, "factor");
        return edit(args, "Scale Faces", [&](MeshDocument::Edit& e, const PartMesh& p) {
            const std::vector<std::int32_t> all = faces_in_model(p, faces);
            if (e.check(med_scale_faces(e.model(), all.data(), static_cast<std::int32_t>(all.size()), factor, nullptr, e.change())) <= 0) {
                throw Refusal("Scale faces failed for " + std::to_string(all.size()) + " faces at factor " + java_text(factor));
            }
        });
    }

    using Border = std::int32_t (*)(med_model*, const std::int32_t*, std::int32_t, float, med_change*);
    Reply border(const Value& args, const std::string& label, std::string_view amount, Border operation) const {
        need_text(args, kPart);
        const std::vector<int> faces = need_ints(args, "local_face_ids");
        const float by = need_float(args, amount);
        std::vector<std::int32_t> quads;
        return edit(args, label, [&](MeshDocument::Edit& e, const PartMesh& p) {
            const std::vector<std::int32_t> all = faces_in_model(p, faces);
            if (e.check(operation(e.model(), all.data(), static_cast<std::int32_t>(all.size()), by, e.change())) <= 0) {
                throw Refusal(label + " failed for " + std::to_string(all.size()) + " faces");
            }
            // Of each: the face, n, its n quads, its n new vertices.
            const std::int32_t* results = nullptr;
            const std::int64_t n = med_results(e.model(), &results);
            for (std::int64_t i = 0; i + 1 < n; i += 2 + 2 * std::int64_t{results[i + 1]}) quads.insert(quads.end(), results + i + 2, results + i + 2 + results[i + 1]);
        }, [&](const MeshDocument& d, std::size_t place) -> Reply {
            const PartMesh p = part_mesh(d.model(), place);
            Array own;
            for (const std::int32_t f : quads) {
                const std::int32_t local = f - p.part.face_start;
                own.push_back(local >= 0 && local < p.part.face_count ? local : -1);
            }
            return Object{{"newLocalFaceIds", std::move(own)}, {"newGlobalFaceIds", ints(quads)}, {"part", part_view(p)}};
        });
    }

private:
    static PartMesh mesh_of(const MeshDocument& d, std::string_view name) { return part_mesh(d.model(), part_named(*d.state(), name)); }

    // {ok, part, verts, tris}, or the whole part when it was asked for.
    static Reply ack(const Value& args, const MeshDocument& d, std::size_t place) {
        const PartMesh p = part_mesh(d.model(), place);
        if (flag_or(args, "verbose", false)) return part_view(p);
        return Object{{"ok", true}, {"part", p.name()}, {"verts", p.vertices()}, {"tris", p.triangles()}};
    }

    // One step on the part that is meant, and what is said about it then.
    template <typename What, typename Say>
    Reply edit(const Value& args, const std::string& label, What&& what, Say&& say) const {
        const std::string name = need_text(args, kPart);
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            const std::size_t place = part_named(*d->state(), name);
            d->edit(label, [&](MeshDocument::Edit& e) { what(e, part_mesh(e.model(), place)); });
            return say(std::as_const(*d), place);
        });
    }
    template <typename What>
    Reply edit(const Value& args, const std::string& label, What&& what) const {
        return edit(args, label, what, [&](const MeshDocument& d, std::size_t place) { return ack(args, d, place); });
    }

    static std::array<std::int32_t, 2> edge_of(const PartMesh& p, int index) {
        const auto all = edges_of(p);
        if (index < 0 || static_cast<std::size_t>(index) >= all.size()) {
            throw Refusal("Edge index out of bounds: " + std::to_string(index) + " (part has " + std::to_string(all.size()) + " edges)");
        }
        return all[static_cast<std::size_t>(index)];
    }

    static std::vector<std::int32_t> vertices_of(const PartMesh& p, std::string_view element, int index) {
        if (element == "vertex") return {index};
        if (element == "edge") {
            const auto ends = edge_of(p, index);
            return {ends.begin(), ends.end()};
        }
        auto faces = faces_of(p);
        const auto at = faces.find(index);
        if (at == faces.end()) throw Refusal("Face id not found in part: " + std::to_string(index));
        return std::move(at->second);
    }

    static Value local_box(std::span<const float> xyz) {
        if (xyz.size() < 3) return {};
        Vec low{xyz[0], xyz[1], xyz[2]}, high = low, middle{}, size{};
        for (std::size_t i = 0; i < xyz.size(); ++i) low[i % 3] = std::min(low[i % 3], xyz[i]), high[i % 3] = std::max(high[i % 3], xyz[i]);
        for (std::size_t i = 0; i < 3; ++i) middle[i] = (low[i] + high[i]) * 0.5f, size[i] = high[i] - low[i];
        return Object{{"min", exact(low)}, {"max", exact(high)}, {"center", exact(middle)}, {"size", exact(size)}};
    }

    // Without what it hangs from.
    static Mat4 own_matrix(const PartMesh& p) {
        const med_part& a = p.part;
        const Vec origin{a.origin[0], a.origin[1], a.origin[2]};
        const Mat4 turned = matrix_of({sum(origin, {a.position[0], a.position[1], a.position[2]}), {a.rotation[0], a.rotation[1], a.rotation[2]}, {a.scale[0], a.scale[1], a.scale[2]}});
        Mat4 back = identity();
        for (std::size_t i = 0; i < 3; ++i) back[12 + i] = -origin[i];
        return product(turned, back);
    }

    MainThread& main_;
    ModelDesk* desk_;
};

}  // namespace

ToolGroup model_tools(const Services& s) {
    ToolGroup g = contract_group("core.model");
    const ModelParts p(s);
    const auto handle = [&](std::string_view name, Reply (ModelParts::*run)(const Value&) const) { g.handle(name, [p, run](const Value& a) { return (p.*run)(a); }); };
    handle("list_parts", &ModelParts::list);
    handle("get_part", &ModelParts::get);
    handle("inspect_part", &ModelParts::inspect);
    handle("create_part", &ModelParts::create);
    handle("delete_part", &ModelParts::remove);
    handle("duplicate_part", &ModelParts::duplicate);
    handle("rename_part", &ModelParts::rename);
    handle("part_transform", &ModelParts::transform);
    handle("set_part_visibility", &ModelParts::show);
    handle("select_part", &ModelParts::select);
    handle("part_mesh", &ModelParts::mesh);
    handle("part_move", &ModelParts::move);
    handle("set_part_geometry", &ModelParts::set_geometry);
    handle("subdivide_edge", &ModelParts::subdivide);
    handle("scale_faces", &ModelParts::scale_faces);
    g.handle("inset_faces", [p](const Value& a) { return p.border(a, "Inset Faces", "amount", med_inset_faces); });
    g.handle("extrude_faces", [p](const Value& a) { return p.border(a, "Extrude Faces", "distance", med_extrude_faces); });
    handle_shading(g, s);
    return g;
}

}  // namespace mason::editor::agent
