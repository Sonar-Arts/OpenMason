#include "script/model_commands.hpp"

#include "model/face_texture.hpp"

#include <algorithm>

namespace mason::editor::script {

namespace {

constexpr const char* kShapes[MED_SHAPE_COUNT] = {"cube", "pyramid", "pane", "sprite", "cylinder", "cone", "sphere", "hemisphere", "wedge", "torus", "cross"};
constexpr std::string_view kLayers[] = {"OPAQUE", "CUTOUT", "TRANSLUCENT"};

std::string joined(const std::vector<std::string>& all, std::size_t most = static_cast<std::size_t>(-1)) {
    std::string out;
    for (std::size_t i = 0; i < std::min(most, all.size()); ++i) out += (i ? ", " : "") + all[i];
    return out;
}

int shape_of(const Text& name) {
    const std::string valid = "valid shapes: " + joined({std::begin(kShapes), std::end(kShapes)});
    if (!name || blank(*name)) throw CommandError("shape is required", valid);
    const std::string wanted = upper(trimmed(*name));
    for (int i = 0; i < MED_SHAPE_COUNT; ++i) {
        if (upper(kShapes[i]) == wanted) return i;
    }
    throw CommandError("Unknown shape '" + *name + "'", valid);
}

int layer_of(const Text& name) {
    if (!name || blank(*name)) return 0;
    const auto at = std::ranges::find(kLayers, upper(trimmed(*name)));
    if (at == std::end(kLayers)) throw CommandError("Unknown render layer '" + *name + "'", "valid layers: opaque, cutout, translucent");
    return static_cast<int>(at - std::begin(kLayers));
}

std::uint32_t tint_of(const std::optional<Ints>& rgba) {
    if (!rgba) return 0xFFFFFFFFu;
    if (rgba->size() != 4) throw CommandError("tint must be [r,g,b,a] with values 0..255");
    for (const int c : *rgba) {
        if (c < 0 || c > 255) throw CommandError("tint components must be 0..255, got " + std::to_string(c));
    }
    const auto at = [&](std::size_t i) { return static_cast<std::uint32_t>((*rgba)[i]); };
    return at(3) << 24 | at(0) << 16 | at(1) << 8 | at(2);  // alpha in front: as files have had it from the first script on
}

void put3(std::array<float, 12>& placed, std::size_t which, const Vec3& v) { std::ranges::copy(v, placed.begin() + static_cast<std::ptrdiff_t>(which * 3)); }
enum : std::size_t { kOrigin, kPosition, kRotation, kScale };

std::string text(const char* s) { return s ? s : ""; }
std::int32_t size32(std::size_t n) { return static_cast<std::int32_t>(n); }
void vector_field(Object& o, const char* name, const Vector& v) {
    if (v) o.emplace_back(name, numbers(std::span<const float>(*v)));
}

}  // namespace

Value PartInfo::value() const { return Object{{"id", id}, {"name", name}, {"verts", vertices}, {"faces", faces}, {"tris", triangles}}; }

// ---- Finding -------------------------------------------------------------------------------------------------------------------

std::vector<PartRow> ModelCommands::parts() const {
    std::vector<PartRow> out;
    for (int i = 0; i < med_part_count(model()); ++i) {
        med_part p{};
        if (med_part_at(model(), i, &p) != MED_OK) refuse();
        PartRow row{i, text(p.id), text(p.name), text(p.parent), p.locked != 0, {}, p.face_start};
        const float* const from[] = {p.origin, p.position, p.rotation, p.scale};
        for (std::size_t k = 0; k < 4; ++k) put3(row.placed, k, {from[k][0], from[k][1], from[k][2]});
        out.push_back(std::move(row));
    }
    return out;
}

std::vector<std::string> ModelCommands::names() const {
    std::vector<std::string> out;
    for (PartRow& p : parts()) out.push_back(std::move(p.name));
    return out;
}

PartRow ModelCommands::part(const Text& given) const {
    if (!given || blank(*given)) throw CommandError("part name is required");
    const std::vector<PartRow> all = parts();
    auto at = std::ranges::find(all, *given, &PartRow::id);
    if (at == all.end()) at = std::ranges::find(all, *given, &PartRow::name);
    if (at != all.end()) return *at;
    throw CommandError("No part '" + *given + "' (" + (all.empty() ? "none exist yet" : "known parts: " + joined(names(), 15)) + ")", "part names are case-sensitive");
}

void ModelCommands::need_new_name(const Text& name) const {
    if (!name || blank(*name)) throw CommandError("part name is required");
    if (std::ranges::contains(names(), *name)) throw CommandError("A part named '" + *name + "' already exists", "pick a unique name; scripts address parts by name");
}

void ModelCommands::check_faces(const PartRow& p, const Ints& faces) const {
    if (faces.empty()) throw CommandError("faces must be a non-empty selection", "use face indices or a facing direction like \"+y\"");
    med_geometry g{};
    if (med_part_geometry(model(), p.place, &g) != MED_OK) refuse();
    for (const int f : faces) {
        if (f >= 0 && f < g.face_count) continue;
        throw CommandError("face id " + std::to_string(f) + " out of range; part '" + p.name + "' has faces 0.." + std::to_string(g.face_count - 1));
    }
}

PartInfo ModelCommands::info(const Text& given) const {
    const PartRow p = part(given);
    med_geometry g{};
    if (med_part_geometry(model(), p.place, &g) != MED_OK) refuse();
    return {p.id, p.name, g.vertex_count, g.face_count, g.index_count / 3};
}

// ---- Parts ---------------------------------------------------------------------------------------------------------------------

void ModelCommands::put(int place, const std::array<float, 12>& placed) {
    const std::int32_t at = place;
    edit_.check(med_parts_transform(model(), &at, placed.data(), 1, edit_.change()));
}

PartInfo ModelCommands::create(const Text& shape, const Text& name, const Vector& size, const Vector& position, const Vector& rotation, const Text& parent) {
    const int kind = shape_of(shape);
    need_new_name(name);
    const Vec3 s = size.value_or(Vec3{1, 1, 1});
    if (s[0] <= 0 || s[1] <= 0 || s[2] <= 0) {
        throw CommandError("size must be positive on every axis, got [" + shown(s[0]) + ", " + shown(s[1]) + ", " + shown(s[2]) + "]", "sizes are full extents in model units");
    }
    med_geometry g{};
    if (med_shape(kind, s.data(), &g) != MED_OK) refuse();
    const std::string id = edit_.new_id();
    med_part made{};
    made.id = id.c_str();
    made.name = name->c_str();
    std::ranges::fill(made.scale, 1.0f);
    made.visible = 1;
    const int at = edit_.check(med_part_add(model(), &made, &g, edit_.change()));
    if (position || rotation) {
        std::array<float, 12> placed{};
        put3(placed, kPosition, position.value_or(Vec3{}));
        put3(placed, kRotation, rotation.value_or(Vec3{}));
        put3(placed, kScale, {1, 1, 1});
        put(at, placed);
    }
    if (parent) attach(name, parent, false);

    Object op{{"shape", kShapes[kind]}, {"name", *name}, {"size", numbers(std::span<const float>(s))}};
    vector_field(op, "position", position);
    vector_field(op, "rotation", rotation);
    if (parent) op.emplace_back("parent", *parent);
    trace_.note("create_part", std::move(op));
    return info(name);
}

PartInfo ModelCommands::duplicate(const Text& given, const Text& name, const Vector& offset) {
    const PartRow from = part(given);
    need_new_name(name);
    const int at = edit_.check(med_part_duplicate(model(), from.place, edit_.new_id().c_str(), edit_.change()));
    edit_.check(med_part_rename(model(), at, name->c_str()));
    std::array<float, 12> placed = from.placed;
    if (offset) {
        for (std::size_t k = 0; k < 3; ++k) placed[kPosition * 3 + k] += (*offset)[k];
    }
    put(at, placed);

    Object op{{"part", from.name}, {"name", *name}};
    vector_field(op, "offset", offset);
    trace_.note("duplicate_part", std::move(op));
    return info(name);
}

// Positions change sides, and triangles their winding, so that faces still look outward.
PartInfo ModelCommands::mirror(const Text& given, char axis, const Text& name) {
    const PartRow from = part(given);
    const char low = axis >= 'A' && axis <= 'Z' ? static_cast<char>(axis - 'A' + 'a') : axis;
    if (low < 'x' || low > 'z') throw CommandError(std::string("Unknown mirror axis '") + axis + "'", "use \"x\", \"y\" or \"z\"");
    const auto k = static_cast<std::size_t>(low - 'x');
    const std::string called = name.value_or(from.name + "_mirror");
    need_new_name(called);

    PartGeometry g = PartGeometry::of(model(), from.place);
    for (std::size_t i = k; i < g.positions.size(); i += 3) g.positions[i] = -g.positions[i];
    for (std::size_t i = 0; i + 2 < g.indices.size(); i += 3) std::swap(g.indices[i + 1], g.indices[i + 2]);
    g.count_faces();
    const std::string id = edit_.new_id();
    med_part made{};
    made.id = id.c_str();
    made.name = called.c_str();
    std::ranges::fill(made.scale, 1.0f);
    made.visible = 1;
    const med_geometry view = g.view();
    const int at = edit_.check(med_part_add(model(), &made, &view, edit_.change()));
    std::array<float, 12> placed = from.placed;
    placed[kOrigin * 3 + k] = -placed[kOrigin * 3 + k];
    placed[kPosition * 3 + k] = -placed[kPosition * 3 + k];
    for (std::size_t other = 0; other < 3; ++other) {
        if (other != k) placed[kRotation * 3 + other] = -placed[kRotation * 3 + other];
    }
    put(at, placed);
    if (!from.parent.empty()) edit_.check(med_part_attach(model(), at, from.parent.c_str(), edit_.change()));

    trace_.note("mirror_part", {{"part", from.name}, {"axis", std::string(1, low)}, {"name", called}});
    return info(called);
}

void ModelCommands::remove(const Text& given) {
    const PartRow p = part(given);
    edit_.check(med_part_remove(model(), p.place, edit_.change()));
    trace_.note("remove_part", {{"part", p.name}});
}

PartInfo ModelCommands::rename(const Text& given, const Text& name) {
    const PartRow p = part(given);
    need_new_name(name);
    edit_.check(med_part_rename(model(), p.place, name->c_str()));
    trace_.note("rename_part", {{"part", p.name}, {"name", *name}});
    return info(name);
}

void ModelCommands::attach(const Text& given, const Text& parent, bool noted) {
    const PartRow p = part(given);
    const std::optional<PartRow> to = parent ? std::optional(part(parent)) : std::nullopt;
    if (edit_.check(med_part_attach(model(), p.place, to ? to->id.c_str() : nullptr, edit_.change())) == MED_NONE) {
        throw CommandError("Cannot parent '" + p.name + "' to '" + parent.value_or("null") + "'", "parenting to a descendant would create a cycle");
    }
    if (!noted) return;
    Object op{{"part", p.name}};
    if (to) op.emplace_back("parent", to->name);
    trace_.note("set_parent", std::move(op));
}

void ModelCommands::show(const Text& given, bool visible) {
    const PartRow p = part(given);
    edit_.check(med_part_show(model(), p.place, visible, edit_.change()));
    trace_.note("set_visibility", {{"part", p.name}, {"visible", visible}});
}

// ---- Where they are ------------------------------------------------------------------------------------------------------------

void ModelCommands::place(const Text& given, const Vector& origin, const Vector& position, const Vector& rotation, const Vector& scale) {
    PartRow p = part(given);
    if (origin) put3(p.placed, kOrigin, *origin);
    if (position) put3(p.placed, kPosition, *position);
    if (rotation) put3(p.placed, kRotation, *rotation);
    if (scale) put3(p.placed, kScale, *scale);
    put(p.place, p.placed);
    Object op{{"part", p.name}};
    vector_field(op, "origin", origin);
    vector_field(op, "position", position);
    vector_field(op, "rotation", rotation);
    vector_field(op, "scale", scale);
    trace_.note("set_transform", std::move(op));
}

void ModelCommands::move(const Text& given, const Vec3& by) {
    PartRow p = part(given);
    for (std::size_t k = 0; k < 3; ++k) p.placed[kPosition * 3 + k] += by[k];
    put(p.place, p.placed);
    trace_.note("translate", {{"part", p.name}, {"delta", numbers(std::span<const float>(by))}});
}

void ModelCommands::turn(const Text& given, const Vec3& by) {
    PartRow p = part(given);
    for (std::size_t k = 0; k < 3; ++k) p.placed[kRotation * 3 + k] += by[k];
    put(p.place, p.placed);
    trace_.note("rotate", {{"part", p.name}, {"delta", numbers(std::span<const float>(by))}});
}

void ModelCommands::scale(const Text& given, const Vec3& by) {
    PartRow p = part(given);
    for (std::size_t k = 0; k < 3; ++k) p.placed[kScale * 3 + k] *= by[k];
    put(p.place, p.placed);
    trace_.note("scale", {{"part", p.name}, {"factors", numbers(std::span<const float>(by))}});
}

// ---- Faces ---------------------------------------------------------------------------------------------------------------------

Ints ModelCommands::facing(const Text& given, const Text& direction) const {
    const PartRow p = part(given);
    return faces_towards(model(), p.place, p.name, direction);
}

std::map<int, int> ModelCommands::give_geometry(const PartRow& p, const PartMesh& mesh) {
    PartMesh::Flat flat = mesh.flatten();
    std::vector<std::int32_t> moved;
    for (const auto& [before, now] : flat.now) {
        if (before != now) moved.insert(moved.end(), {p.face_start + before, p.face_start + now});
    }
    if (!moved.empty()) edit_.check(med_renumber_mappings(model(), moved.data(), size32(moved.size() / 2)));
    const med_geometry g = flat.geometry.view();
    if (p.locked || edit_.check(med_part_set_geometry(model(), p.place, &g, edit_.change())) == MED_NONE) {
        throw CommandError("Geometry update failed for part '" + p.name + "'");
    }
    return std::move(flat.now);
}

Ints ModelCommands::ring(const Text& given, const Ints& faces, const char* op, const char* field, float amount) {
    const PartRow p = part(given);
    check_faces(p, faces);
    const PartMesh mesh(PartGeometry::of(model(), p.place));
    const bool outward = std::string_view(op) == "extrude_faces";
    const auto made = (outward ? med_extrude_faces : med_inset_faces)(mesh.model(), faces.data(), size32(faces.size()), amount, nullptr);
    if (made < MED_NONE) refuse();
    if (made <= 0) throw CommandError(std::string(outward ? "Extrude produced no faces (offset=" : "Inset produced no faces (amount=") + shown(amount) + ")");
    // Each: the face, n, its n quads, its n new vertices.
    std::vector<std::array<int, 2>> quads;  // and the face they were made of
    const std::int32_t* r = nullptr;
    const std::int64_t length = med_results(mesh.model(), &r);
    for (std::int64_t i = 0; i < length; i += 2 + 2 * r[i + 1]) {
        for (std::int32_t k = 0; k < r[i + 1]; ++k) quads.push_back({r[i + 2 + k], r[i]});
    }
    const std::map<int, int> now = give_geometry(p, mesh);

    // The new ones look like the face they were made of.
    const int start = part(p.id).face_start;
    Ints out;
    for (const auto& [quad, source] : quads) {
        const auto at = now.find(quad), from = now.find(source);
        if (at == now.end()) continue;
        out.push_back(at->second);
        const auto shown_there = from == now.end() ? std::nullopt : mapping_at(model(), start + from->second);
        const std::int32_t face = start + at->second, material = shown_there ? shown_there->map.material_id : 0;
        edit_.check(med_map_whole(model(), &face, &material, 1));
    }
    trace_.note(op, {{"part", p.name}, {"faces", numbers(faces)}, {field, number(amount)}});
    return out;
}

Ints ModelCommands::extrude(const Text& given, const Ints& faces, float offset) { return ring(given, faces, "extrude_faces", "offset", offset); }

Ints ModelCommands::inset(const Text& given, const Ints& faces, float amount) {
    if (amount <= 0) throw CommandError("inset amount must be > 0, got " + shown(amount));
    return ring(given, faces, "inset_faces", "amount", amount);
}

void ModelCommands::scale_faces(const Text& given, const Ints& faces, float factor, const Vector& pivot) {
    const PartRow p = part(given);
    check_faces(p, faces);
    const PartMesh mesh(PartGeometry::of(model(), p.place));
    const std::int32_t moved = med_scale_faces(mesh.model(), faces.data(), size32(faces.size()), factor, pivot ? pivot->data() : nullptr, nullptr);
    if (moved < MED_NONE) refuse();
    if (moved <= 0) throw CommandError("Scale faces moved no vertices (factor=" + shown(factor) + ")");
    give_geometry(p, mesh);
    Object op{{"part", p.name}, {"faces", numbers(faces)}, {"factor", number(factor)}};
    vector_field(op, "pivot", pivot);
    trace_.note("scale_faces", std::move(op));
}

void ModelCommands::delete_faces(const Text& given, const Ints& faces) {
    const PartRow p = part(given);
    check_faces(p, faces);
    const PartMesh mesh(PartGeometry::of(model(), p.place));
    for (const int f : faces) {
        const std::int32_t rc = med_delete_face(mesh.model(), f, nullptr);
        if (rc < MED_NONE) refuse();
        if (rc == MED_NONE) throw CommandError("Face " + std::to_string(f) + " not found in part '" + p.name + "'");
        edit_.check(med_unmap_face(model(), p.face_start + f));
    }
    give_geometry(p, mesh);
    trace_.note("delete_faces", {{"part", p.name}, {"faces", numbers(faces)}});
}

// ---- Vertices ------------------------------------------------------------------------------------------------------------------

int ModelCommands::subdivide(const Text& given, int a, int b, float t) {
    if (!(t > 0.0f && t < 1.0f)) throw CommandError("t must be strictly between 0 and 1, got " + shown(t), "0.5 inserts the vertex at the edge midpoint");
    const PartRow p = part(given);
    const PartMesh mesh(PartGeometry::of(model(), p.place));
    const auto vertex = [&](int v) {
        const int out = mesh.vertex_of(v);
        if (out >= 0) return out;
        throw CommandError("vertex index " + std::to_string(v) + " out of range; part '" + p.name + "' has vertices 0.." + std::to_string(mesh.vertices_in_part() - 1));
    };
    const int from = vertex(a), to = vertex(b);
    const std::int32_t made = med_subdivide_edge(mesh.model(), from, to, t, nullptr);
    if (made < MED_NONE) refuse();
    if (made < 0) {
        throw CommandError("No edge between vertices " + std::to_string(a) + " and " + std::to_string(b) + " in part '" + p.name + "'",
                           "vertex pairs must be endpoints of an existing edge");
    }
    const void* xyz = nullptr;
    med_array(mesh.model(), MED_POSITIONS, &xyz);
    const float* const at = static_cast<const float*>(xyz) + made * 3;
    const Vec3 there{at[0], at[1], at[2]};
    give_geometry(p, mesh);
    trace_.note("subdivide_edge", {{"part", p.name}, {"v_a", a}, {"v_b", b}, {"t", number(t)}});

    const PartGeometry g = PartGeometry::of(model(), p.place);
    for (int i = 0; i < g.vertex_count(); ++i) {
        const Vec3 v = g.vertex(i);
        const float dx = v[0] - there[0], dy = v[1] - there[1], dz = v[2] - there[2];
        if (dx * dx + dy * dy + dz * dz < 1e-8f) return i;
    }
    return -1;
}

void ModelCommands::move_vertices(const Text& given, const Ints& vertices, const Vec3& xyz, bool absolute) {
    const PartRow p = part(given);
    const PartGeometry g = PartGeometry::of(model(), p.place);
    if (g.positions.empty()) throw CommandError("Part '" + p.name + "' has no geometry");
    for (const int v : vertices) {
        if (v < 0 || v >= g.vertex_count()) {
            throw CommandError("vertex index " + std::to_string(v) + " out of range; part '" + p.name + "' has vertices 0.." + std::to_string(g.vertex_count() - 1));
        }
    }
    for (const int v : vertices) {
        Vec3 to = xyz;
        if (!absolute) {
            const Vec3 from = g.vertex(v);
            for (std::size_t k = 0; k < 3; ++k) to[k] = from[k] + xyz[k];
        }
        edit_.check(med_part_move_vertex(model(), p.place, v, to.data(), edit_.change()));
    }
    trace_.note("move_vertices", {{"part", p.name}, {"vertices", numbers(vertices)}, {"xyz", numbers(std::span<const float>(xyz))}, {"absolute", absolute}});
}

Vec3 ModelCommands::vertex(const Text& given, int v) const {
    const PartRow p = part(given);
    const PartGeometry g = PartGeometry::of(model(), p.place);
    if (g.positions.empty()) throw CommandError("Part '" + p.name + "' has no geometry");
    if (v < 0 || v >= g.vertex_count()) {
        throw CommandError("vertex index " + std::to_string(v) + " out of range; part '" + p.name + "' has vertices 0.." + std::to_string(g.vertex_count() - 1));
    }
    return g.vertex(v);
}

PartInfo ModelCommands::replace_geometry(const Text& given, const std::vector<float>& vertices, const Ints& triangles, const std::optional<std::vector<float>>& uvs,
                                         const std::optional<Ints>& faces) {
    const PartRow p = part(given);
    if (vertices.size() < 9 || vertices.size() % 3 != 0) throw CommandError("vertices must be a flat [x,y,z,...] array with at least 3 vertices");
    if (triangles.size() < 3 || triangles.size() % 3 != 0) throw CommandError("indices must be a flat triangle array (length divisible by 3)");
    const std::size_t count = vertices.size() / 3;
    for (const int i : triangles) {
        if (i < 0 || static_cast<std::size_t>(i) >= count) throw CommandError("index " + std::to_string(i) + " out of range (part has " + std::to_string(count) + " vertices)");
    }
    if (uvs && uvs->size() != count * 2) {
        throw CommandError("tex_coords length must be 2 × vertex count (" + std::to_string(count * 2) + "), got " + std::to_string(uvs->size()));
    }
    if (faces && faces->size() != triangles.size() / 3) {
        throw CommandError("triangle_to_face_id length must equal triangle count (" + std::to_string(triangles.size() / 3) + "), got " + std::to_string(faces->size()));
    }
    PartGeometry g;
    g.positions = vertices;
    g.uvs = uvs.value_or(std::vector<float>(count * 2));
    g.indices.assign(triangles.begin(), triangles.end());
    if (faces) g.faces.assign(faces->begin(), faces->end());
    else for (std::size_t t = 0; t < triangles.size() / 3; ++t) g.faces.push_back(size32(t));
    g.has_uvs = g.has_faces = true;
    g.count_faces();
    const med_geometry view = g.view();
    if (p.locked || edit_.check(med_part_set_geometry(model(), p.place, &view, edit_.change())) == MED_NONE) {
        throw CommandError("Geometry replace failed for part '" + p.name + "'");
    }
    Object op{{"part", p.name}, {"vertices", numbers(vertices)}, {"indices", numbers(triangles)}};
    if (uvs) op.emplace_back("tex_coords", numbers(*uvs));
    op.emplace_back("triangle_to_face_id", numbers(Ints(g.faces.begin(), g.faces.end())));
    trace_.note("set_geometry", std::move(op));
    return info(p.name);
}

// ---- Materials -----------------------------------------------------------------------------------------------------------------

std::optional<int> ModelCommands::material_named(std::string_view name) const {
    for (int i = 0; i < med_material_count(model()); ++i) {
        med_material m{};
        if (med_material_at(model(), i, &m) == MED_OK && text(m.name) == name) return m.id;
    }
    return std::nullopt;
}

int ModelCommands::define_material(const Text& name, const std::optional<Ints>& tint, bool emissive, const Text& layer) {
    if (!name || blank(*name)) throw CommandError("material name is required");
    MaterialRecord made;
    made.name = *name;
    made.layer = layer_of(layer);
    made.tint = tint_of(tint);
    made.emissive = emissive;
    if (const auto known = material_named(*name)) {
        made.id = *known;
        made.texture = material_at(model(), *known)->texture;
    } else {
        for (int i = 0; i < med_material_count(model()); ++i) {
            med_material m{};
            if (med_material_at(model(), i, &m) == MED_OK) made.id = std::max(made.id, m.id);
        }
        ++made.id;
    }
    set_material(edit_, made);

    Object op{{"name", *name}};
    if (tint) op.emplace_back("tint", numbers(*tint));
    if (emissive) op.emplace_back("emissive", true);
    if (made.layer != 0) op.emplace_back("layer", kLayers[made.layer]);
    trace_.note("define_material", std::move(op));
    return made.id;
}

void ModelCommands::give_material(const Text& given, const Ints& faces, const Text& name) {
    const PartRow p = part(given);
    check_faces(p, faces);
    const auto material = name ? material_named(*name) : std::nullopt;
    if (!material) {
        std::vector<std::string> known;
        for (int i = 0; i < med_material_count(model()); ++i) {
            med_material m{};
            if (med_material_at(model(), i, &m) == MED_OK) known.push_back(text(m.name));
        }
        throw CommandError("No material '" + name.value_or("null") + "'. Known: " + joined(known), "define it first with define_material");
    }
    for (const int f : faces) {
        const std::int32_t face = p.face_start + f, id = *material;
        edit_.check(med_map_whole(model(), &face, &id, 1));
    }
    trace_.note("set_face_material", {{"part", p.name}, {"faces", numbers(faces)}, {"material", *name}});
}

void ModelCommands::give_uvs(const Text& given, const Ints& faces, const std::vector<float>& region, int rotation) {
    const PartRow p = part(given);
    check_faces(p, faces);
    if (region.size() != 4) throw CommandError("region must be [u0,v0,u1,v1] with values in 0..1");
    if (rotation != 0 && rotation != 90 && rotation != 180 && rotation != 270) {
        throw std::invalid_argument("Invalid UV rotation: " + std::to_string(rotation) + " (must be 0, 90, 180, or 270)");
    }
    for (const int f : faces) {
        const std::int32_t face = p.face_start + f, plain = 0;
        const auto now = mapping_at(model(), face);
        const co_face_mapping to{face, now ? now->map.material_id : 0, region[0], region[1], region[2], region[3], rotation, 0};
        edit_.check(med_map_faces(model(), &to, &plain, 1));
    }
    Object op{{"part", p.name}, {"faces", numbers(faces)}, {"region", numbers(region)}};
    if (rotation != 0) op.emplace_back("rotation", rotation);
    trace_.note("set_face_uv", std::move(op));
}

}  // namespace mason::editor::script
