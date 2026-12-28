// Replay the Java Model workspace's recorded mesh steps (MeshStepsFixtureTest).
#include "editor_mesh_test.hpp"

#include "core/files.hpp"
#include "cenda/model.h"
#include "mason/model_edit.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mesh_test {

namespace {

std::string case_name, line_name;

void different(std::string_view section, std::string_view detail) {
    const std::string section_text(section), detail_text(detail);
    std::fprintf(stderr, "%s line %s: %s: %s\n", case_name.c_str(), line_name.c_str(),
                 section_text.c_str(), detail_text.c_str());
    ++failures;
}

std::string read_required(const fs::path& file) {
    const auto text = read_file(file);
    if (!text) throw std::runtime_error("cannot read " + file.string());
    return *text;
}

std::vector<std::string> words(const std::string& line) {
    std::istringstream in(line);
    std::vector<std::string> out;
    for (std::string word; in >> word;) out.push_back(std::move(word));
    return out;
}

std::int32_t integer(const std::string& text) {
    return static_cast<std::int32_t>(std::stoi(text));
}

std::uint32_t hexadecimal(const std::string& text) {
    return static_cast<std::uint32_t>(std::stoul(text, nullptr, 16));
}

float float_from_hex(const std::string& text) {
    return std::bit_cast<float>(hexadecimal(text));
}

std::vector<std::int32_t> integers(const std::string& text) {
    std::vector<std::int32_t> out;
    if (text.empty()) return out;
    std::size_t first = 0;
    while (first <= text.size()) {
        const std::size_t comma = text.find(',', first);
        out.push_back(integer(text.substr(first, comma == std::string::npos ? comma : comma - first)));
        if (comma == std::string::npos) break;
        first = comma + 1;
    }
    return out;
}

std::vector<float> floats(const std::string& text) {
    std::vector<float> out;
    if (text.empty()) return out;
    std::size_t first = 0;
    while (first <= text.size()) {
        const std::size_t comma = text.find(',', first);
        out.push_back(float_from_hex(text.substr(first, comma == std::string::npos ? comma : comma - first)));
        if (comma == std::string::npos) break;
        first = comma + 1;
    }
    return out;
}

std::int32_t shape_number(const std::string& name) {
    constexpr std::array<std::string_view, 11> names{"cube", "pyramid", "pane", "sprite", "cylinder", "cone",
                                                     "sphere", "hemisphere", "wedge", "torus", "cross"};
    for (std::size_t i = 0; i < names.size(); ++i)
        if (names[i] == name) return static_cast<std::int32_t>(i);
    throw std::runtime_error("unknown shape " + name);
}

std::int32_t layer_number(const std::string& name) {
    if (name == "OPAQUE") return 0;
    if (name == "CUTOUT") return 1;
    if (name == "TRANSLUCENT") return 2;
    throw std::runtime_error("unknown render layer " + name);
}

std::string part_id(MeshDocument::Edit& e, std::int32_t part) {
    med_part p{};
    e.check(med_part_at(e.model(), part, &p));
    return p.id ? std::string(p.id) : std::string();
}

void edit(MeshDocument& d, const std::vector<std::string>& t) {
    // Some steps change nothing, in Java too: those are no steps to undo.
    d.edit(t[0], [&](MeshDocument::Edit& e) {
        const std::string& op = t[0];
        if (op == "add") {
            const float size[3] = {float_from_hex(t[4]), float_from_hex(t[5]), float_from_hex(t[6])};
            med_geometry geometry{};
            e.check(med_shape(shape_number(t[1]), size, &geometry));
            med_part part{};
            part.id = t[2].c_str();
            part.name = t[3].c_str();
            for (int k = 0; k < 3; ++k) part.origin[k] = float_from_hex(t[static_cast<std::size_t>(7 + k)]);
            part.scale[0] = part.scale[1] = part.scale[2] = 1.0f;
            part.visible = 1;
            e.check(med_part_add(e.model(), &part, &geometry, e.change()));
        } else if (op == "transform") {
            const std::int32_t part = integer(t[1]);
            float transform[12];
            for (int k = 0; k < 12; ++k) transform[k] = float_from_hex(t[static_cast<std::size_t>(k) + 2]);
            e.check(med_parts_transform(e.model(), &part, transform, 1, e.change()));
        } else if (op == "parent") {
            const std::int32_t child = integer(t[1]);
            const std::string parent = t[2] == "-" ? std::string() : part_id(e, integer(t[2]));
            e.check(med_part_attach(e.model(), child, t[2] == "-" ? nullptr : parent.c_str(), e.change()));
        } else if (op == "show") {
            e.check(med_part_show(e.model(), integer(t[1]), integer(t[2]), e.change()));
        } else if (op == "lock") {
            e.check(med_part_lock(e.model(), integer(t[1]), integer(t[2])));
        } else if (op == "duplicate") {
            e.check(med_part_duplicate(e.model(), integer(t[1]), t[2].c_str(), e.change()));
        } else if (op == "merge") {
            const auto parts = integers(t[1]);
            e.check(med_parts_merge(e.model(), parts.data(), static_cast<std::int32_t>(parts.size()),
                                    t[2].c_str(), t[3].c_str(), e.change()));
        } else if (op == "remove") {
            e.check(med_part_remove(e.model(), integer(t[1]), e.change()));
        } else if (op == "rename") {
            e.check(med_part_rename(e.model(), integer(t[1]), t[2].c_str()));
        } else if (op == "model") {
            for (int k = 0; k < 9; ++k) e.file().placed[static_cast<std::size_t>(k)] = float_from_hex(t[static_cast<std::size_t>(k) + 1]);
        } else if (op == "extrude" || op == "inset") {
            const std::int32_t face = integer(t[1]);
            const float amount = float_from_hex(t[2]);
            if (op == "extrude") e.check(med_extrude_faces(e.model(), &face, 1, amount, e.change()));
            else e.check(med_inset_faces(e.model(), &face, 1, amount, e.change()));
        } else if (op == "subdivide") {
            const std::int32_t a = integer(t[1]), b = integer(t[2]);
            e.check(med_subdivide_edge(e.model(), a, b, float_from_hex(t[3]), e.change()));
        } else if (op == "split") {
            const std::int32_t a = integer(t[1]), b = integer(t[2]);
            e.check(med_split_faces(e.model(), a, b, e.change()));
        } else if (op == "delete") {
            e.check(med_delete_face(e.model(), integer(t[1]), e.change()));
        } else if (op == "create") {
            const auto vertices = integers(t[1]);
            e.check(med_create_face(e.model(), vertices.data(), static_cast<std::int32_t>(vertices.size()),
                                    integer(t[2]), e.change()));
        } else if (op == "mergev") {
            const std::int32_t keep = integer(t[1]);
            const auto others = integers(t[2]);
            e.check(med_merge_vertices(e.model(), keep, others.data(), static_cast<std::int32_t>(others.size()), e.change()));
        } else if (op == "scale") {
            const auto faces = integers(t[1]);
            e.check(med_scale_faces(e.model(), faces.data(), static_cast<std::int32_t>(faces.size()),
                                    float_from_hex(t[2]), nullptr, e.change()));
        } else if (op == "drag") {
            const std::int32_t vertex = integer(t[1]);
            const float to[3] = {float_from_hex(t[2]), float_from_hex(t[3]), float_from_hex(t[4])};
            const auto corners = integers(t[5]);
            const auto positions = floats(t[6]);
            if (positions.size() != corners.size() * 3) throw std::runtime_error("drag position count");
            e.check(med_move_vertices(e.model(), &vertex, to, 1, e.change()));
            e.check(med_commit(e.model(), e.change()));
            e.check(med_parts_take_corners(e.model(), corners.data(), positions.data(),
                                           static_cast<std::int32_t>(corners.size())));
        } else if (op == "material") {
            med_material material{};
            material.id = integer(t[1]);
            material.name = t[2].c_str();
            material.layer = layer_number(t[3]);
            material.emissive = integer(t[4]);
            material.tint = hexadecimal(t[5]);
            material.has_base = 1;
            for (int k = 0; k < 4; ++k) material.base[k] = float_from_hex(t[static_cast<std::size_t>(k) + 6]);
            e.check(med_set_material(e.model(), &material));
        } else if (op == "map") {
            co_face_mapping mapping{};
            mapping.face_id = integer(t[1]);
            mapping.material_id = integer(t[2]);
            mapping.u0 = float_from_hex(t[3]);
            mapping.v0 = float_from_hex(t[4]);
            mapping.u1 = float_from_hex(t[5]);
            mapping.v1 = float_from_hex(t[6]);
            mapping.uv_rotation_degrees = integer(t[7]);
            mapping.auto_resize = integer(t[8]);
            const std::int32_t flags[1] = {0};
            e.check(med_map_faces(e.model(), &mapping, flags, 1));
            e.check(med_derive(e.model(), e.change()));
        } else if (op == "unmap") {
            e.check(med_unmap_face(e.model(), integer(t[1])));
            e.check(med_derive(e.model(), e.change()));
        } else if (op == "whole") {
            const auto faces = integers(t[1]);
            std::vector<std::int32_t> materials(faces.size(), integer(t[2]));
            e.check(med_map_whole(e.model(), faces.data(), materials.data(), static_cast<std::int32_t>(faces.size())));
            e.check(med_derive(e.model(), e.change()));
        } else if (op == "shade") {
            const auto faces = integers(t[1]);
            e.check(med_shade_faces(e.model(), faces.data(), static_cast<std::int32_t>(faces.size()),
                                    integer(t[2]), e.change()));
        } else if (op == "auto") {
            const std::int32_t part = integer(t[1]);
            const auto faces = integers(t[2]);
            e.check(med_shade_auto(e.model(), &part, 1, faces.data(), static_cast<std::int32_t>(faces.size()),
                                   float_from_hex(t[3]), e.change()));
        } else if (op == "sharp") {
            const std::int32_t part = integer(t[1]);
            float edges[6];
            for (int k = 0; k < 6; ++k) edges[k] = float_from_hex(t[static_cast<std::size_t>(k) + 2]);
            e.check(med_mark_sharp(e.model(), &part, 1, edges, 1, integer(t[8]), e.change()));
        } else if (op == "clearsharp") {
            const std::int32_t part = integer(t[1]);
            e.check(med_clear_sharp(e.model(), &part, 1, e.change()));
        } else {
            throw std::runtime_error("unknown step " + op);
        }
    });
}

bool same_float(float a, float b) {
#if defined(__x86_64__) && defined(__linux__)
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
#else
    return std::abs(a - b) <= 1e-5f;
#endif
}

bool same_string(const char* a, const char* b) {
    if ((a == nullptr) != (b == nullptr)) return false;
    return a == nullptr || std::string_view(a) == std::string_view(b);
}

template <typename T>
struct ArrayView {
    const T* data = nullptr;
    std::int64_t count = -1;
};

template <typename T>
ArrayView<T> array(const co_doc* document, std::int32_t which) {
    const void* data = nullptr;
    const std::int64_t count = co_doc_mesh_array(document, which, &data);
    return {static_cast<const T*>(data), count};
}

template <typename T>
void compare_array(const co_doc* actual, const co_doc* expected, std::int32_t which,
                   std::string_view section, bool floats_too) {
    const auto a = array<T>(actual, which), b = array<T>(expected, which);
    if (a.count != b.count || (a.count > 0 && (a.data == nullptr || b.data == nullptr))) {
        different(section, "array length");
        return;
    }
    for (std::int64_t i = 0; i < a.count; ++i) {
        const std::size_t at = static_cast<std::size_t>(i);
        const bool same = floats_too ? same_float(static_cast<float>(a.data[at]), static_cast<float>(b.data[at]))
                                     : a.data[at] == b.data[at];
        if (!same) {
            different(section, "element " + std::to_string(i));
            return;
        }
    }
}

void compare_float_array(const co_doc* actual, const co_doc* expected, std::int32_t which,
                         std::string_view section) {
    compare_array<float>(actual, expected, which, section, true);
}

void compare_int_array(const co_doc* actual, const co_doc* expected, std::int32_t which,
                       std::string_view section) {
    compare_array<std::int32_t>(actual, expected, which, section, false);
}

template <typename T, typename Get>
std::vector<T> records(const co_doc* document, Get get) {
    const std::int32_t count = get(document, nullptr, 0);
    if (count < 0) throw std::runtime_error(co_last_error());
    std::vector<T> out(static_cast<std::size_t>(count));
    if (count > 0) {
        const std::int32_t got = get(document, out.data(), count);
        if (got < 0) throw std::runtime_error(co_last_error());
        out.resize(static_cast<std::size_t>(std::min(got, count)));
    }
    return out;
}

bool same_floats(const float* a, const float* b, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) if (!same_float(a[i], b[i])) return false;
    return true;
}

void compare_mappings(const co_doc* actual, const co_doc* expected) {
    const auto a = records<co_face_mapping>(actual, co_doc_face_mappings_get);
    const auto b = records<co_face_mapping>(expected, co_doc_face_mappings_get);
    if (a.size() != b.size()) {
        different("mappings", "count");
        return;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i];
        const auto& y = b[i];
        const bool same = x.face_id == y.face_id && x.material_id == y.material_id &&
                          same_float(x.u0, y.u0) && same_float(x.v0, y.v0) &&
                          same_float(x.u1, y.u1) && same_float(x.v1, y.v1) &&
                          x.uv_rotation_degrees == y.uv_rotation_degrees && x.auto_resize == y.auto_resize;
        if (!same) {
            different("mappings", "record " + std::to_string(i));
            return;
        }
    }
}

// The picture a material names, if the file has it: Java writes a name for one without a picture, too.
std::string picture_of(const co_doc* document, const co_material& m) {
    return m.texture_file && co_doc_entry_find(document, CO_ENTRIES_IMAGES, m.texture_file) >= 0 ? m.texture_file : "";
}

void compare_materials(const co_doc* actual, const co_doc* expected) {
    const auto a = records<co_material>(actual, co_doc_materials_get);
    const auto b = records<co_material>(expected, co_doc_materials_get);
    if (a.size() != b.size()) {
        different("materials", "count");
        return;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i];
        const auto& y = b[i];
        const bool same = same_string(x.name, y.name) && picture_of(actual, x) == picture_of(expected, y) &&
                          same_string(x.render_layer, y.render_layer) && x.material_id == y.material_id &&
                          x.emissive == y.emissive && x.tint_color == y.tint_color &&
                          x.has_base_color == y.has_base_color && same_floats(x.base_color, y.base_color, 4);
        if (!same) {
            different("materials", "record " + std::to_string(i));
            return;
        }
    }
}

void compare_parts(const co_doc* actual, const co_doc* expected) {
    const auto a = records<co_part>(actual, co_doc_parts_get);
    const auto b = records<co_part>(expected, co_doc_parts_get);
    if (a.size() != b.size()) {
        different("parts", "count");
        return;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i];
        const auto& y = b[i];
        const bool same = same_string(x.id, y.id) && same_string(x.name, y.name) &&
                          same_string(x.parent_id, y.parent_id) && same_string(x.bone_id, y.bone_id) &&
                          same_floats(x.origin, y.origin, 3) && same_floats(x.pos, y.pos, 3) &&
                          same_floats(x.rot, y.rot, 3) && same_floats(x.scale, y.scale, 3) &&
                          x.vertex_start == y.vertex_start && x.vertex_count == y.vertex_count &&
                          x.index_start == y.index_start && x.index_count == y.index_count &&
                          x.face_start == y.face_start && x.face_count == y.face_count &&
                          x.visible == y.visible && x.locked == y.locked;
        if (!same) {
            different("parts", "record " + std::to_string(i));
            return;
        }
    }
}

void compare_bones(const co_doc* actual, const co_doc* expected) {
    const auto a = records<co_bone>(actual, co_doc_bones_get);
    const auto b = records<co_bone>(expected, co_doc_bones_get);
    if (a.size() != b.size()) {
        different("bones", "count");
        return;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i];
        const auto& y = b[i];
        const bool same = same_string(x.id, y.id) && same_string(x.name, y.name) &&
                          same_string(x.parent_bone_id, y.parent_bone_id) &&
                          same_floats(x.origin, y.origin, 3) && same_floats(x.pos, y.pos, 3) &&
                          same_floats(x.rot, y.rot, 3) && same_floats(x.endpoint, y.endpoint, 3);
        if (!same) {
            different("bones", "record " + std::to_string(i));
            return;
        }
    }
}

void compare_sockets(const co_doc* actual, const co_doc* expected) {
    const auto a = records<co_attachment>(actual, co_doc_attachments_get);
    const auto b = records<co_attachment>(expected, co_doc_attachments_get);
    if (a.size() != b.size()) {
        different("sockets", "count");
        return;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i];
        const auto& y = b[i];
        const bool same = same_string(x.id, y.id) && same_string(x.name, y.name) &&
                          same_string(x.parent_part_id, y.parent_part_id) &&
                          same_string(x.parent_part_name, y.parent_part_name) &&
                          same_floats(x.pos, y.pos, 3) && same_floats(x.rot, y.rot, 3) &&
                          same_floats(x.scale, y.scale, 3) && x.reserved == y.reserved;
        if (!same) {
            different("sockets", "record " + std::to_string(i));
            return;
        }
    }
}

void compare_model_transform(const co_doc* actual, const co_doc* expected) {
    std::array<float, 9> a{}, b{};
    if (co_doc_model_transform_get(actual, a.data()) != CO_OK ||
        co_doc_model_transform_get(expected, b.data()) != CO_OK) {
        different("model transform", "read");
        return;
    }
    if (!same_floats(a.data(), b.data(), a.size())) different("model transform", "values");
}

void compare_shading(const co_doc* actual, const co_doc* expected) {
    const std::uint32_t* a_words = nullptr;
    const std::uint32_t* b_words = nullptr;
    const std::int64_t a_count = co_doc_shading_smooth(actual, &a_words);
    const std::int64_t b_count = co_doc_shading_smooth(expected, &b_words);
    if (a_count != b_count || (a_count > 0 && (a_words == nullptr || b_words == nullptr))) {
        different("shading.smooth", "word count");
    } else {
        for (std::int64_t i = 0; i < a_count; ++i) {
            if (a_words[static_cast<std::size_t>(i)] != b_words[static_cast<std::size_t>(i)]) {
                different("shading.smooth", "word " + std::to_string(i));
                break;
            }
        }
    }

    const std::uint32_t* a_pairs = nullptr;
    const std::uint32_t* b_pairs = nullptr;
    const std::int64_t a_edges = co_doc_shading_sharp_edges(actual, &a_pairs);
    const std::int64_t b_edges = co_doc_shading_sharp_edges(expected, &b_pairs);
    if (a_edges != b_edges || (a_edges > 0 && (a_pairs == nullptr || b_pairs == nullptr))) {
        different("shading.sharpEdges", "edge count");
    } else {
        const std::size_t count = static_cast<std::size_t>(a_edges) * 2;
        for (std::size_t i = 0; i < count; ++i) {
            if (a_pairs[i] != b_pairs[i]) {
                different("shading.sharpEdges", "pair " + std::to_string(i));
                break;
            }
        }
    }

    float a_degrees = 0, b_degrees = 0;
    const std::int32_t a_auto = co_doc_shading_auto_smooth(actual, &a_degrees);
    const std::int32_t b_auto = co_doc_shading_auto_smooth(expected, &b_degrees);
    if (a_auto != b_auto || (a_auto == 1 && !same_float(a_degrees, b_degrees)))
        different("shading.autoSmooth", "value");

    const std::int32_t* a_vertices = nullptr;
    const std::int32_t* b_vertices = nullptr;
    const std::int16_t* a_oct = nullptr;
    const std::int16_t* b_oct = nullptr;
    const std::int64_t a_normals = co_doc_shading_custom_normals(actual, &a_vertices, &a_oct);
    const std::int64_t b_normals = co_doc_shading_custom_normals(expected, &b_vertices, &b_oct);
    if (a_normals != b_normals || (a_normals > 0 &&
                                   (a_vertices == nullptr || b_vertices == nullptr || a_oct == nullptr || b_oct == nullptr))) {
        different("shading.customNormals", "row count");
        return;
    }
    for (std::int64_t i = 0; i < a_normals; ++i) {
        const std::size_t at = static_cast<std::size_t>(i);
        if (a_vertices[at] != b_vertices[at] || a_oct[at * 2] != b_oct[at * 2] || a_oct[at * 2 + 1] != b_oct[at * 2 + 1]) {
            different("shading.customNormals", "row " + std::to_string(i));
            break;
        }
    }
}

using Doc = Handle<co_doc, co_doc_destroy>;

Doc read_document(const std::string& bytes) {
    std::int32_t result = 0;
    Doc document(co_doc_read(reinterpret_cast<const std::uint8_t*>(bytes.data()), static_cast<std::int64_t>(bytes.size()),
                             &result));
    if (!document) throw std::runtime_error(co_last_error());
    return document;
}

void compare_files(const std::string& actual_bytes, const std::string& expected_bytes) {
    const Doc actual = read_document(actual_bytes), expected = read_document(expected_bytes);
    compare_float_array(actual.get(), expected.get(), CO_MESH_VERTICES, "mesh.positions");
    compare_float_array(actual.get(), expected.get(), CO_MESH_TEX_COORDS, "mesh.uvs");
    compare_int_array(actual.get(), expected.get(), CO_MESH_INDICES, "mesh.indices");
    compare_int_array(actual.get(), expected.get(), CO_MESH_TRIANGLE_FACE_IDS, "mesh.faceIds");
    compare_mappings(actual.get(), expected.get());
    compare_materials(actual.get(), expected.get());
    compare_parts(actual.get(), expected.get());
    compare_model_transform(actual.get(), expected.get());
    compare_shading(actual.get(), expected.get());
    compare_bones(actual.get(), expected.get());
    compare_sockets(actual.get(), expected.get());
}

void replay_case(const fs::path& folder, const std::string& name) {
    case_name = name;
    line_name = "open";
    const std::string steps = read_required(folder / (name + ".steps"));
    std::istringstream input(steps);
    std::vector<std::string> lines;
    for (std::string line; std::getline(input, line);) if (!line.empty()) lines.push_back(line);
    if (lines.empty() || words(lines.front()) != std::vector<std::string>{"open", "start.omo"}) {
        different("open", "expected open start.omo");
        return;
    }

    const std::string start_bytes = read_required(folder / "start.omo");
    MeshDocument document(folder / "start.omo");
    std::string last_saved, last_line;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        line_name = lines[i];
        const auto t = words(lines[i]);
        if (t[0] == "save") {
            const std::string actual = write_mesh(document.file());
            last_saved = read_required(folder / t[1]);
            last_line = lines[i];
            compare_files(actual, last_saved);
        } else {
            try {
                edit(document, t);
            } catch (const std::exception& e) {
                different("edit", e.what());
            }
        }
    }

    int steps_to_undo = 0;
    while (document.history().can_undo()) {
        if (!document.history().undo()) {
            different("undo", "refused");
            break;
        }
        ++steps_to_undo;
    }
    line_name = "undo";
    if (document.bytes() != start_bytes) different("bytes", "not the opened file");
    if (document.unsaved()) different("state", "still unsaved");

    for (int i = 0; i < steps_to_undo; ++i) {
        if (!document.history().redo()) {
            different("redo", "refused");
            break;
        }
    }
    line_name = last_line.empty() ? "redo" : last_line;
    if (!last_saved.empty()) compare_files(write_mesh(document.file()), last_saved);
    if (document.history().can_redo()) different("redo", "steps remain");
}

}  // namespace

void replay() {
    const fs::path folder = fs::path(MASON_EDITOR_FIXTURES) / "meshes";
    for (const char* name : {"shapes", "topology", "textures", "shading"}) {
        try {
            replay_case(folder, name);
        } catch (const std::exception& e) {
            case_name = name;
            if (line_name.empty()) line_name = "open";
            different("exception", e.what());
        }
    }
}

}  // namespace mesh_test
