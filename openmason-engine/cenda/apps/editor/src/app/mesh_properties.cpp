#include "app/mesh_workspace.hpp"
#include "app/ui.hpp"
#include "core/files.hpp"
#include "model/model_asset.hpp"
#include "view/viewport.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace mason::editor {

namespace {

std::int32_t size32(std::size_t n) { return static_cast<std::int32_t>(n); }

std::string text(const char* value) { return value ? value : ""; }

bool valid_image(const cenda::omformat::RgbaImage& image) {
    return image.width > 0 && image.height > 0 &&
           image.pixels.size() == static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * std::size_t{4};
}

struct MaterialRecord {
    std::int32_t id = 0;
    std::int32_t texture = 0;
    std::int32_t layer = 0;
    bool emissive = false;
    std::uint32_t tint = 0xFFFFFFFFu;
    bool has_base = false;
    std::array<float, 4> base{1.f, 1.f, 1.f, 1.f};
    std::string name;
};

std::optional<MaterialRecord> material_at(med_model* model, std::int32_t id) {
    for (std::int32_t i = 0; i < med_material_count(model); ++i) {
        med_material raw{};
        if (med_material_at(model, i, &raw) != MED_OK || raw.id != id) continue;
        MaterialRecord out;
        out.id = raw.id;
        out.texture = raw.texture;
        out.layer = raw.layer;
        out.emissive = raw.emissive != 0;
        out.tint = raw.tint;
        out.has_base = raw.has_base != 0;
        if (out.has_base) std::copy_n(raw.base, 4, out.base.begin());
        out.name = text(raw.name);
        return out;
    }
    return std::nullopt;
}

med_material as_med_material(const MaterialRecord& record) {
    med_material out{};
    out.id = record.id;
    out.texture = record.texture;
    out.layer = record.layer;
    out.emissive = record.emissive ? 1 : 0;
    out.tint = record.tint;
    out.has_base = record.has_base ? 1 : 0;
    std::copy(record.base.begin(), record.base.end(), out.base);
    out.name = record.name.c_str();
    return out;
}

// med_set_material replaces the record. Keep its name alive while the native call reads it.
template <typename Change>
void update_material(MeshDocument::Edit& e, std::int32_t id, Change change) {
    const auto old = material_at(e.model(), id);
    if (!old) throw std::runtime_error("The material no longer exists");
    MaterialRecord updated = *old;
    change(updated);
    const med_material raw = as_med_material(updated);
    e.check(med_set_material(e.model(), &raw));
}

std::int32_t next_material_id(med_model* model) {
    std::int64_t next = 101;
    for (std::int32_t i = 0; i < med_material_count(model); ++i) {
        med_material raw{};
        if (med_material_at(model, i, &raw) != MED_OK) continue;
        next = std::max(next, static_cast<std::int64_t>(raw.id) + 1);
    }
    if (next > std::numeric_limits<std::int32_t>::max()) throw std::runtime_error("No material id is left");
    return static_cast<std::int32_t>(next);
}

std::string material_name(med_model* model, std::int32_t id) {
    if (const auto record = material_at(model, id); record && !record->name.empty()) return record->name;
    return id == 0 ? "Default" : "Unknown material";
}

struct MappingRecord {
    co_face_mapping map{};
    std::int32_t flags = 0;
};

std::optional<MappingRecord> mapping_at(med_model* model, std::int32_t face) {
    const std::int32_t count = med_mappings(model, nullptr, nullptr, 0);
    if (count <= 0) return std::nullopt;
    std::vector<co_face_mapping> maps(static_cast<std::size_t>(count));
    std::vector<std::int32_t> flags(static_cast<std::size_t>(count), 0);
    const std::int32_t got = med_mappings(model, maps.data(), flags.data(), count);
    if (got < 0) return std::nullopt;
    const std::int32_t n = std::min(got, count);
    for (std::int32_t i = 0; i < n; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if (maps[index].face_id == face) return MappingRecord{maps[index], flags[index]};
    }
    return std::nullopt;
}

std::vector<std::int32_t> live_faces(const OpenMesh& m, const std::vector<std::int32_t>& faces) {
    const auto ids = m.derived<std::int32_t>(CO_MESH_A_FACE_IDS);
    std::vector<std::int32_t> out;
    for (const std::int32_t face : faces) {
        if (std::ranges::contains(ids, face)) out.push_back(face);
    }
    return out;
}

std::weak_ptr<Document> weak_document(const DocumentSet& documents, const OpenMesh& m) {
    for (const auto& document : documents.all()) {
        if (document.get() == &m) return document;
    }
    return {};
}

// A file dialog answers later, possibly after this model has been closed.
auto later_picture(const DocumentSet& documents, const OpenMesh& m, std::function<void(OpenMesh&, const fs::path&)> what) {
    auto open = weak_document(documents, m);
    return [open = std::move(open), what = std::move(what)](const fs::path& file) {
        if (auto still = open.lock()) what(static_cast<OpenMesh&>(*still), file);
    };
}

std::shared_ptr<const MeshPicture> picture_of(const fs::path& file, std::string* error) {
    const auto fail = [&](const std::string& why) -> std::shared_ptr<const MeshPicture> {
        if (error) *error = to_utf8(file.filename()) + ": " + why;
        return nullptr;
    };
    if (error) error->clear();
    const std::string extension = lower(to_utf8(file.extension()));
    if (extension != ".png" && extension != ".omt") return fail("is not a PNG or OMT file");
    try {
        const auto bytes = read_file(file);
        if (!bytes) return fail("cannot be read");
        auto picture = std::make_shared<MeshPicture>();
        if (extension == ".png") {
            picture->png = *bytes;
            const auto input = std::as_bytes(std::span<const char>(bytes->data(), bytes->size()));
            if (!cenda::omformat::decode_image(input, picture->image) || !valid_image(picture->image)) return fail("is not a readable PNG");
        } else {
            picture->image = load_texture(*bytes);
            if (!valid_image(picture->image)) return fail("is not a readable OMT texture");
            picture->png = encode_png(picture->image.width, picture->image.height, 4, picture->image.pixels.data());
        }
        return picture;
    } catch (const std::exception& e) {
        return fail(e.what());
    }
}

std::shared_ptr<const MeshPicture> required_picture(const fs::path& file) {
    std::string error;
    auto picture = picture_of(file, &error);
    if (!picture) throw std::runtime_error(error.empty() ? to_utf8(file.filename()) + ": cannot be read" : error);
    return picture;
}

struct TextState {
    std::string value;
    bool editing = false;
    int frame = -1;
};

std::map<ImGuiID, TextState>& text_states() {
    static std::map<ImGuiID, TextState> states;
    return states;
}

// Keep the typed value while the field is active, and commit only when it is left or Enter is pressed.
template <typename Commit>
void text_field(const char* label, const std::string& initial, Commit commit) {
    TextState& state = text_states()[ImGui::GetID(label)];
    const int frame = ImGui::GetFrameCount();
    // A field that was not drawn last frame has not been left by the user.
    if (state.editing && state.frame != frame && state.frame != frame - 1) state.editing = false;
    state.frame = frame;
    if (!state.editing) state.value = initial;
    const bool entered = ImGui::InputText(label, &state.value, ImGuiInputTextFlags_EnterReturnsTrue);
    const bool active = ImGui::IsItemActive();
    const bool left = ImGui::IsItemDeactivatedAfterEdit();
    if (entered || (state.editing && left)) {
        const std::string value = state.value;
        const bool keep_active = entered && active;
        state.editing = keep_active;
        if (value != initial) commit(value);
        if (!keep_active) state.value = initial;
        return;
    }
    if (active) {
        state.editing = true;
        return;
    }
    state.editing = false;
    state.value = initial;
}

template <std::size_t N>
bool finite(const std::array<float, N>& values) {
    for (const float value : values) {
        if (!std::isfinite(value)) return false;
    }
    return true;
}

struct ShadingTarget {
    std::vector<std::int32_t> faces, parts;
    bool face_mode = false;

    const std::int32_t* face_data() const { return face_mode ? faces.data() : nullptr; }
    std::int32_t face_count() const { return face_mode ? size32(faces.size()) : 0; }
    const std::int32_t* part_data() const { return !face_mode && !parts.empty() ? parts.data() : nullptr; }
    std::int32_t part_count() const { return !face_mode ? size32(parts.size()) : 0; }
};

std::vector<float> edge_positions(const OpenMesh& m) {
    const auto positions = m.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    const std::size_t vertices = positions.size() / 3;
    const auto& ends = m.selection.edge_ends();
    std::vector<float> out;
    out.reserve(ends.size() * 6);
    for (const auto& edge : ends) {
        const std::int32_t a = edge[0], b = edge[1];
        if (a < 0 || b < 0 || static_cast<std::size_t>(a) >= vertices || static_cast<std::size_t>(b) >= vertices) continue;
        for (std::size_t k = 0; k < 3; ++k) out.push_back(positions[static_cast<std::size_t>(a) * 3 + k]);
        for (std::size_t k = 0; k < 3; ++k) out.push_back(positions[static_cast<std::size_t>(b) * 3 + k]);
    }
    return out;
}

constexpr const char* kLayerNames[] = {"Opaque", "Cutout", "Translucent"};

}  // namespace

void MeshWorkspace::draw_properties(OpenMesh& m) {
    const auto header = [](const char* title, const auto& draw) {
        if (ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen)) draw();
    };

    header("Model", [&] {
        text_field("Name", m.file().name, [&](const std::string& name) {
            edit(m, "Rename Model", [&](MeshDocument::Edit& e) { e.file().name = name; });
        });

        const auto apply = [&](const char* label, const std::array<float, 9>& placed, const std::string& merge_key) {
            if (!finite(placed)) return;
            edit(m, label, [&](MeshDocument::Edit& e) { e.file().placed = placed; }, merge_key);
        };
        const auto drag = [&](const char* label, const char* action, std::size_t offset, float step, const char* format,
                              const std::string& merge_key) {
            std::array<float, 3> values{m.file().placed[offset], m.file().placed[offset + 1], m.file().placed[offset + 2]};
            if (!ImGui::DragFloat3(label, values.data(), step, 0.f, 0.f, format)) return;
            auto placed = m.file().placed;
            for (std::size_t c = 0; c < 3; ++c) placed[offset + c] = values[c];
            apply(action, placed, merge_key);
        };
        drag("Position", "Move Model", 0, 0.01f, "%.3f", "model:position");
        drag("Rotation", "Turn Model", 3, 0.5f, "%.1f", "model:rotation");

        static bool uniform_scale = true;
        ImGui::Checkbox("Uniform", &uniform_scale);
        std::array<float, 3> scale{m.file().placed[6], m.file().placed[7], m.file().placed[8]};
        if (ImGui::DragFloat3("Scale", scale.data(), 0.01f, 0.1f, 3.f, "%.3f", ImGuiSliderFlags_AlwaysClamp)) {
            if (uniform_scale) {
                const float value = std::clamp(std::max({scale[0], scale[1], scale[2]}), 0.1f, 3.f);
                scale.fill(value);
            }
            auto placed = m.file().placed;
            for (std::size_t c = 0; c < 3; ++c) placed[6 + c] = scale[c];
            apply("Resize Model", placed, "model:scale");
        }
        if (ImGui::Button("Reset")) {
            const std::array<float, 9> reset{0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f};
            apply("Reset Model", reset, {});
        }

        ImGui::TextUnformatted("Texture");
        const auto& own = m.file().own_texture;
        const bool has_own = own && !own->empty();
        struct SizeCache {
            std::shared_ptr<const std::string> texture;
            int width = 0, height = 0;
            bool valid = false;
        };
        static SizeCache cache;
        if (cache.texture != own) {
            cache.texture = own;
            cache.width = cache.height = 0;
            cache.valid = false;
            if (own && !own->empty()) {
                const auto image = load_texture(*own);
                cache.valid = valid_image(image);
                if (cache.valid) cache.width = image.width, cache.height = image.height;
            }
        }
        if (!has_own) {
            ImGui::TextDisabled("None");
        } else if (cache.valid) {
            ImGui::TextDisabled("Texture size: %d x %d", cache.width, cache.height);
        } else {
            ImGui::TextDisabled("Texture size: unknown");
        }

        ImGui::BeginDisabled(!pick_picture);
        if (ImGui::Button("Choose...")) {
            pick_picture({".omt", ".png"}, later_picture(documents_, m, [this](OpenMesh& still, const fs::path& file) {
                attempt(still, [&] {
                    const std::string extension = lower(to_utf8(file.extension()));
                    if (extension == ".png") {
                        still.note = "A PNG belongs on faces, as a material. Use New from Picture... in Faces.";
                        return;
                    }
                    if (extension != ".omt") throw std::runtime_error("Choose an OMT or PNG texture");
                    const auto bytes = read_file(file);
                    if (!bytes || !valid_image(load_texture(*bytes))) throw std::runtime_error("Cannot read " + to_utf8(file.filename()));
                    edit(still, "Set Texture", [&](MeshDocument::Edit& e) {
                        e.file().own_texture = std::make_shared<const std::string>(*bytes);
                    });
                });
            }));
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!has_own);
        if (ImGui::Button("Clear")) {
            edit(m, "Clear Texture", [&](MeshDocument::Edit& e) { e.file().own_texture = std::make_shared<const std::string>(); });
        }
        ImGui::EndDisabled();
    });

    if (m.selection.mode() == MeshMode::faces) header("Faces", [&] { draw_faces(m, *m.state()); });
    header("Materials", [&] { draw_material(m, *m.state()); });
    header("Shading", [&] { draw_shading(m, *m.state()); });
    header("Statistics", [&] { draw_statistics(m, *m.state()); });
}

void MeshWorkspace::draw_faces(OpenMesh& m, const MeshState& s) {
    const std::vector<std::int32_t> faces = live_faces(m, m.selection.chosen());
    if (faces.empty()) {
        hint("No face is chosen");
    } else {
        const std::int32_t active = faces.back();
        auto mapping = mapping_at(m.model(), active);
        const std::string active_name = material_name(m.model(), mapping ? mapping->map.material_id : 0);
        ImGui::TextDisabled("Active material: %s", active_name.c_str());
        if (m.material != 0 && !material_at(m.model(), m.material)) m.material = 0;
        const std::string assigned = material_name(m.model(), m.material);
        if (ImGui::BeginCombo("Material", assigned.c_str())) {
            if (ImGui::Selectable("Default", m.material == 0)) m.material = 0;
            for (const MeshState::Material& material : s.materials) {
                ImGui::PushID(material.id);
                const std::string label = material.name.empty() ? "Unnamed" : material.name;
                if (ImGui::Selectable(label.c_str(), m.material == material.id)) m.material = material.id;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        if (ImGui::Button("Set Material")) {
            const std::int32_t material = m.material;
            edit(m, "Set Material", [&](MeshDocument::Edit& e) {
                const std::vector<std::int32_t> materials(faces.size(), material);
                e.check(med_map_whole(e.model(), faces.data(), materials.data(), size32(faces.size())));
                e.check(med_derive(e.model(), e.change()));
            });
            mapping = mapping_at(m.model(), active);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!pick_picture);
        if (ImGui::Button("New from Picture...")) {
            pick_picture({".png", ".omt"}, later_picture(documents_, m, [this, faces](OpenMesh& still, const fs::path& file) {
                attempt(still, [&] {
                    const std::vector<std::int32_t> live = live_faces(still, faces);
                    if (live.empty()) {
                        still.note = "The chosen faces no longer exist";
                        return;
                    }
                    const auto picture = required_picture(file);
                    const std::string name = to_utf8(file.filename());
                    std::int32_t made = MED_NONE;
                    const bool done = edit(still, "Assign Texture", [&](MeshDocument::Edit& e) {
                        const std::int32_t id = next_material_id(e.model());
                        MaterialRecord record;
                        record.id = id;
                        record.name = name;
                        const med_material raw = as_med_material(record);
                        e.check(med_set_material(e.model(), &raw));
                        e.file().pictures[id] = picture;
                        const std::vector<std::int32_t> materials(live.size(), id);
                        e.check(med_map_whole(e.model(), live.data(), materials.data(), size32(live.size())));
                        e.check(med_derive(e.model(), e.change()));
                        made = id;
                    });
                    if (done && made >= 0) still.material = made;
                });
            }));
        }
        ImGui::EndDisabled();

        if (mapping && faces.size() == 1) {
            MappingRecord updated = *mapping;
            bool changed = false;
            // Do not clamp here: an authored rectangle can lie outside 0 .. 1.
            changed |= ImGui::DragFloat("U0", &updated.map.u0, 1.f / 64.f, 0.f, 1.f, "%.4f");
            changed |= ImGui::DragFloat("V0", &updated.map.v0, 1.f / 64.f, 0.f, 1.f, "%.4f");
            changed |= ImGui::DragFloat("U1", &updated.map.u1, 1.f / 64.f, 0.f, 1.f, "%.4f");
            changed |= ImGui::DragFloat("V1", &updated.map.v1, 1.f / 64.f, 0.f, 1.f, "%.4f");

            std::int32_t rotation = updated.map.uv_rotation_degrees;
            const std::string rotation_label = std::to_string(rotation);
            if (ImGui::BeginCombo("Rotation", rotation_label.c_str())) {
                constexpr std::array<int, 4> turns{0, 90, 180, 270};
                for (const int turn : turns) {
                    const std::string label = std::to_string(turn);
                    if (ImGui::Selectable(label.c_str(), turn == rotation)) rotation = turn;
                }
                ImGui::EndCombo();
            }
            if (rotation != updated.map.uv_rotation_degrees) {
                updated.map.uv_rotation_degrees = rotation;
                changed = true;
            }
            bool auto_resize = updated.map.auto_resize != 0;
            if (ImGui::Checkbox("Auto Resize", &auto_resize)) {
                updated.map.auto_resize = auto_resize ? 1 : 0;
                changed = true;
            }
            if (ImGui::Button("Whole Texture")) {
                updated.map.u0 = updated.map.v0 = 0.f;
                updated.map.u1 = updated.map.v1 = 1.f;
                changed = true;
            }
            if (changed) {
                edit(m, "Map Face", [&](MeshDocument::Edit& e) {
                    e.check(med_map_faces(e.model(), &updated.map, &updated.flags, 1));
                    e.check(med_derive(e.model(), e.change()));
                }, std::format("face:{}", active));
            }
            if (ImGui::Button("Unmap")) {
                edit(m, "Unmap Face", [&](MeshDocument::Edit& e) {
                    e.check(med_unmap_face(e.model(), active));
                    e.check(med_derive(e.model(), e.change()));
                });
            }
        }
    }

    if (ImGui::Button("Pack UVs")) {
        float stats[2]{};
        edit(m, "Pack UVs", [&](MeshDocument::Edit& e) {
            e.check(med_pack_uvs(e.model(), stats));
            e.check(med_derive(e.model(), e.change()));
        });
        if (m.error.empty()) m.note = std::format("{:.1f}% of the texture is used", static_cast<double>(stats[1]) * 100.0);
    }
}

void MeshWorkspace::draw_material(OpenMesh& m, const MeshState& s) {
    if (m.material != 0 && !material_at(m.model(), m.material)) m.material = 0;
    const auto change_record = [&](std::int32_t id, const char* field, auto change) {
        return edit(m, "Edit Material", [&](MeshDocument::Edit& e) {
            update_material(e, id, [&](MaterialRecord& record) { change(record); });
        }, std::format("material:{}:{}", id, field));
    };

    if (ImGui::Selectable("Default", m.material == 0)) m.material = 0;
    ImGui::SameLine();
    ImGui::TextDisabled("model texture");
    for (const MeshState::Material& material : s.materials) {
        ImGui::PushID(material.id);
        const std::string label = material.name.empty() ? "Unnamed" : material.name;
        if (ImGui::Selectable(label.c_str(), m.material == material.id, ImGuiSelectableFlags_AllowOverlap)) m.material = material.id;
        ImGui::SameLine();
        std::array<float, 4> color{1.f, 1.f, 1.f, 1.f};
        if (material.color) color = *material.color;
        if (ImGui::ColorEdit4("##colour", color.data(), ImGuiColorEditFlags_NoInputs)) {
            change_record(material.id, "colour", [&](MaterialRecord& record) {
                record.has_base = true;
                record.base = color;
            });
        }
        if (!material.picture) {
            ImGui::SameLine();
            ImGui::TextDisabled("no picture");
        }
        ImGui::PopID();
    }

    if (m.material == 0) {
        ImGui::Separator();
        ImGui::TextDisabled("Default material");
        return;
    }
    const std::int32_t id = m.material;
    const auto record = material_at(m.model(), id);
    if (!record) {
        m.material = 0;
        return;
    }
    ImGui::Separator();
    ImGui::PushID(id);
    text_field("Name", record->name, [&](const std::string& name) {
        change_record(id, "name", [&](MaterialRecord& changed) { changed.name = name; });
    });

    std::int32_t layer = record->layer;
    if (ImGui::Combo("Layer", &layer, kLayerNames, IM_ARRAYSIZE(kLayerNames)) && layer != record->layer) {
        change_record(id, "layer", [&](MaterialRecord& changed) { changed.layer = layer; });
    }
    std::array<float, 4> color{1.f, 1.f, 1.f, 1.f};
    if (record->has_base) color = record->base;
    if (ImGui::ColorEdit4("Colour", color.data())) {
        change_record(id, "colour", [&](MaterialRecord& changed) {
            changed.has_base = true;
            changed.base = color;
        });
    }
    ImGui::BeginDisabled(!record->has_base);
    if (ImGui::Button("Clear Colour")) {
        change_record(id, "colour", [](MaterialRecord& changed) { changed.has_base = false; });
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    bool emissive = record->emissive;
    if (ImGui::Checkbox("Emissive", &emissive) && emissive != record->emissive) {
        change_record(id, "emissive", [&](MaterialRecord& changed) { changed.emissive = emissive; });
    }

    ImGui::BeginDisabled(!pick_picture);
    if (ImGui::Button("Replace Picture...")) {
        pick_picture({".png", ".omt"}, later_picture(documents_, m, [this, id](OpenMesh& still, const fs::path& file) {
            attempt(still, [&] {
                const auto picture = required_picture(file);
                edit(still, "Replace Picture", [&](MeshDocument::Edit& e) {
                    if (!material_at(e.model(), id)) throw std::runtime_error("The material no longer exists");
                    e.file().pictures[id] = picture;
                });
            });
        }));
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (danger_button("Delete")) {
        const bool done = edit(m, "Delete Material", [&](MeshDocument::Edit& e) {
            if (!material_at(e.model(), id)) throw std::runtime_error("The material no longer exists");
            e.check(med_remove_material(e.model(), id));
            e.check(med_derive(e.model(), e.change()));
            e.file().pictures.erase(id);
        });
        if (done && m.material == id) m.material = 0;
    }
    ImGui::PopID();
}

void MeshWorkspace::draw_shading(OpenMesh& m, const MeshState& s) {
    ShadingTarget target;
    if (m.selection.mode() == MeshMode::faces && !m.selection.chosen().empty()) {
        target.faces = live_faces(m, m.selection.chosen());
        target.face_mode = !target.faces.empty();
    }
    if (!target.face_mode) target.parts = m.part_places();

    std::string what;
    if (target.face_mode) {
        what = std::format("{} face{}", target.faces.size(), target.faces.size() == 1 ? "" : "s");
    } else if (target.parts.size() == 1) {
        const std::int32_t place = target.parts.front();
        if (place >= 0 && static_cast<std::size_t>(place) < s.parts.size()) {
            const auto& part = s.parts[static_cast<std::size_t>(place)];
            what = std::format("Part '{}'", part.name.empty() ? part.id : part.name);
        }
    } else if (target.parts.size() > 1) {
        what = std::format("{} parts", target.parts.size());
    } else {
        what = "The whole model";
    }
    if (what.empty()) what = "The whole model";
    hint(what);

    const auto shade = [&](bool smooth, const char* label) {
        edit(m, label, [&](MeshDocument::Edit& e) {
            if (target.face_mode) {
                e.check(med_shade_faces(e.model(), target.faces.data(), size32(target.faces.size()), smooth ? 1 : 0, e.change()));
            } else {
                e.check(med_shade_parts(e.model(), target.part_data(), target.part_count(), smooth ? 1 : 0, e.change()));
            }
        });
    };
    if (ImGui::Button("Smooth")) shade(true, "Shade Smooth");
    ImGui::SameLine();
    if (ImGui::Button("Flat")) shade(false, "Shade Flat");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
    ImGui::DragFloat("Angle", &smooth_angle_, 0.5f, 0.f, 180.f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    if (ImGui::Button("Auto Smooth")) {
        edit(m, "Auto Smooth", [&](MeshDocument::Edit& e) {
            e.check(med_shade_auto(e.model(), target.part_data(), target.part_count(), target.face_data(), target.face_count(), smooth_angle_, e.change()));
        });
    }

    const bool edge_mode = m.selection.mode() == MeshMode::edges;
    const std::vector<float> edges = edge_mode ? edge_positions(m) : std::vector<float>{};
    ImGui::BeginDisabled(!edge_mode || edges.empty());
    if (ImGui::Button("Mark Sharp")) {
        edit(m, "Mark Sharp", [&](MeshDocument::Edit& e) {
            e.check(med_mark_sharp(e.model(), nullptr, 0, edges.data(), size32(edges.size() / 6), 1, e.change()));
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Sharp")) {
        edit(m, "Clear Sharp", [&](MeshDocument::Edit& e) {
            e.check(med_mark_sharp(e.model(), nullptr, 0, edges.data(), size32(edges.size() / 6), 0, e.change()));
        });
    }
    ImGui::EndDisabled();

    if (ImGui::Button("Clear All Sharp")) {
        // med_clear_sharp has no face list: clear the chosen parts, or the whole model.
        const std::vector<std::int32_t> parts = m.part_places();
        edit(m, "Clear All Sharp", [&](MeshDocument::Edit& e) {
            e.check(med_clear_sharp(e.model(), parts.empty() ? nullptr : parts.data(), size32(parts.size()), e.change()));
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Custom Normals")) {
        edit(m, "Clear Custom Normals", [&](MeshDocument::Edit& e) {
            e.check(med_clear_custom_normals(e.model(), target.part_data(), target.part_count(), target.face_data(), target.face_count(), e.change()));
        });
    }

    struct SummaryCache {
        const OpenMesh* owner = nullptr;
        const med_model* model = nullptr;
        std::int64_t revision = -1;
        std::vector<std::string> lines;
    };
    static SummaryCache cache;
    if (cache.owner != &m || cache.model != m.model() || cache.revision != m.revision()) {
        cache.owner = &m;
        cache.model = m.model();
        cache.revision = m.revision();
        cache.lines.clear();
        const std::int32_t count = med_shading_summary(m.model(), nullptr, 0);
        if (count > 0) {
            std::vector<med_shading_info> info(static_cast<std::size_t>(count));
            const std::int32_t got = med_shading_summary(m.model(), info.data(), count);
            const auto state = m.state();
            for (std::int32_t i = 0; i < got && i < count; ++i) {
                const auto& item = info[static_cast<std::size_t>(i)];
                std::string name;
                if (item.part >= 0 && static_cast<std::size_t>(item.part) < state->parts.size()) {
                    const auto& part = state->parts[static_cast<std::size_t>(item.part)];
                    name = part.name.empty() ? part.id : part.name;
                } else if (item.part == -1) {
                    name = "No part";
                } else {
                    name = text(item.key);
                }
                if (name.empty()) name = "Part";
                cache.lines.push_back(std::format("{}; {} of {} faces smooth; {} sharp edges; {} custom normals; angle {:.1f} deg",
                                                  name, item.smooth_faces, item.faces, item.sharp_edges, item.custom_normals,
                                                  static_cast<double>(item.auto_smooth)));
            }
        }
    }
    for (const std::string& line : cache.lines) hint(line);
}

void MeshWorkspace::draw_statistics(OpenMesh& m, const MeshState& s) {
    const auto line = [](const std::string& value) { ImGui::TextUnformatted(value.c_str()); };
    line(std::format("Vertices: {}", s.vertices));
    line(std::format("Edges: {}", s.edges));
    line(std::format("Faces: {}", s.faces));
    line(std::format("Triangles: {}", s.triangles));
    line(std::format("Parts: {}", s.parts.size()));
    line(std::format("Materials: {}", s.materials.size()));
    if (!m.parts.empty()) {
        const int place = s.part(m.parts.back());
        if (place >= 0) {
            const auto& part = s.parts[static_cast<std::size_t>(place)];
            line(std::format("Active part '{}': {} faces, {} vertices, {} triangles", part.name.empty() ? part.id : part.name,
                             part.face_count, part.vertices, part.triangles));
        }
    }
}

}  // namespace mason::editor
