#include "model/scaffold.hpp"

#include "core/log.hpp"
#include "core/project.hpp"
#include "model/model_file.hpp"

#include "cenda/model.h"
#include "mason/model_edit.h"

#include <algorithm>
#include <array>
#include <random>
#include <stdexcept>

namespace mason::editor {

namespace {

// In the order of the MED_ shapes.
constexpr std::array<std::string_view, MED_SHAPE_COUNT> kShapes = {"cube", "pyramid", "pane",  "sprite", "cylinder", "cone",
                                                                   "sphere", "hemisphere", "wedge", "torus", "cross"};

std::string omo_of(const std::string& name, const med_geometry& g) {
    const Handle<co_doc, co_doc_destroy> doc(co_doc_create());
    std::vector<std::int32_t> faces;
    for (int t = 0; t < g.triangle_count; ++t) faces.push_back(g.triangle_faces ? g.triangle_faces[t] : t);
    const std::string id = std::format("part-{:08x}", std::random_device{}());
    co_part part{};
    part.id = id.c_str();
    part.name = name.c_str();
    std::ranges::fill(part.scale, 1.f);
    part.vertex_count = g.vertex_count;
    part.index_count = g.index_count;
    part.face_count = g.face_count;
    part.visible = 1;
    const bool ok = doc && co_doc_set_string(doc.get(), CO_FIELD_OBJECT_NAME, name.c_str()) == CO_OK &&
                    co_doc_set_string(doc.get(), CO_FIELD_MODEL_TYPE, "SINGLE_CUBE") == CO_OK &&
                    co_doc_mesh_set_array(doc.get(), CO_MESH_VERTICES, g.positions, std::int64_t{g.vertex_count} * 3) == CO_OK &&
                    co_doc_mesh_set_array(doc.get(), CO_MESH_TEX_COORDS, g.uvs, g.uvs ? std::int64_t{g.vertex_count} * 2 : -1) == CO_OK &&
                    co_doc_mesh_set_array(doc.get(), CO_MESH_INDICES, g.indices, g.index_count) == CO_OK &&
                    co_doc_mesh_set_array(doc.get(), CO_MESH_TRIANGLE_FACE_IDS, faces.data(), static_cast<std::int64_t>(faces.size())) == CO_OK &&
                    co_doc_set_string(doc.get(), CO_FIELD_UV_MODE, "FLAT") == CO_OK && co_doc_parts_set(doc.get(), &part, 1) == CO_OK;
    const Handle<co_bytes, co_bytes_destroy> bytes(ok ? co_doc_write(doc.get()) : nullptr);
    if (!bytes) throw std::runtime_error(co_last_error());
    return {reinterpret_cast<const char*>(co_bytes_data(bytes.get())), static_cast<std::size_t>(co_bytes_size(bytes.get()))};
}

std::string make(const TemplateModel& m, const GameTargets& targets, const Contributions& known, const std::string& target) {
    med_geometry g{};
    if (!m.shape.empty()) {
        const auto shape = std::ranges::find(kShapes, lower(m.shape));
        if (shape == kShapes.end()) throw std::runtime_error("no shape " + m.shape);
        const float size[3] = {1, 1, 1};
        if (med_shape(static_cast<std::int32_t>(shape - kShapes.begin()), size, &g) != MED_OK) throw std::runtime_error(med_last_error());
        return omo_of(m.name, g);
    }
    const GameTarget* t = known.targets.find(target);
    auto bytes = t ? targets.read(*t, m.asset) : std::nullopt;
    if (!bytes) throw std::runtime_error("the game has no " + m.asset);
    // The shape of the game's model, without its textures.
    const ModelAsset a = ModelFile::open(from_utf8(m.asset), std::move(*bytes), known).model({}, {});
    std::vector<std::int32_t> faces(a.indices.size() / 3);
    std::int32_t next = 0;
    for (const mmd_face& f : a.faces) {
        std::fill_n(faces.begin() + f.first / 3, f.count / 3, next++);
    }
    g.positions = a.positions.data();
    g.uvs = a.uvs.data();
    g.indices = a.indices.data();
    g.triangle_faces = faces.data();
    g.vertex_count = a.vertex_count();
    g.index_count = static_cast<std::int32_t>(a.indices.size());
    g.triangle_count = g.index_count / 3;
    g.face_count = next;
    return omo_of(m.name, g);
}

}  // namespace

std::vector<std::string_view> shape_names() { return {kShapes.begin(), kShapes.end()}; }

fs::path scaffold(const ProjectTemplate& t, const fs::path& folder, const GameTargets& targets, const Contributions& known) {
    fs::path first;
    for (const TemplateModel& m : t.models) {
        const fs::path file = folder / from_utf8(safe_file_name(m.name) + ".omo");
        std::error_code ec;
        try {
            std::string error;
            if (!fs::exists(file, ec) && !write_file(file, make(m, targets, known, t.target), &error)) throw std::runtime_error(error);
            if (m.name == t.open) first = file;
        } catch (const std::exception& e) {
            log_warning("Template model {} not made: {}", m.name, e.what());
        }
    }
    return first;
}

}  // namespace mason::editor
