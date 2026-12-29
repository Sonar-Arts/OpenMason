#include "app/mesh_workspace.hpp"
#include "app/cards.hpp"
#include "app/ui.hpp"
#include "core/files.hpp"
#include "model/model_asset.hpp"
#include "view/viewport.hpp"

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

constexpr const char* kPropertiesPanel = "Model Properties###model.properties";
constexpr const char* kLayerNames[] = {"Opaque", "Cutout", "Translucent"};

// ---- Rows: what it is, dim, at the left; its fields in the rest. All rows have one width for the first.

void row(const char* label) {
    const float start = ImGui::GetCursorPosX(), width = std::clamp(ImGui::GetContentRegionAvail().x * 0.4f, points(70), points(160));
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::SetCursorPosX(start + width);
}

bool axes_row(const char* label, float* values, float step, const char* format, float low = 0, float high = 0) {
    constexpr ImVec4 colors[]{{0.85f, 0.25f, 0.25f, 1}, {0.25f, 0.72f, 0.25f, 1}, {0.25f, 0.45f, 0.90f, 1}};
    constexpr const char *names[]{"X", "Y", "Z"}, *ids[]{"##x", "##y", "##z"};
    row(label);
    ImGui::PushID(label);
    const float pill = points(18), gap = points(4), height = ImGui::GetFrameHeight();
    const float field = std::max(points(24), (ImGui::GetContentRegionAvail().x - gap * 2) / 3 - pill - gap);
    bool changed = false;
    for (int k = 0; k < 3; ++k) {
        if (k > 0) ImGui::SameLine(0, gap);
        const ImVec2 at = ImGui::GetCursorScreenPos(), size = ImGui::CalcTextSize(names[k]);
        ImVec4 back = colors[k];
        back.w = 0.25f;
        ImDrawList* const draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(at, {at.x + pill, at.y + height}, ImGui::GetColorU32(back), points(3));
        draw->AddText({at.x + (pill - size.x) / 2, at.y + (height - size.y) / 2}, ImGui::GetColorU32(colors[k]), names[k]);
        ImGui::Dummy({pill, height});
        ImGui::SameLine(0, gap);
        ImGui::SetNextItemWidth(field);
        changed |= ImGui::DragFloat(ids[k], values + k, step, low, high, format, low < high ? ImGuiSliderFlags_AlwaysClamp : 0);
    }
    ImGui::PopID();
    return changed;
}

void tooltip_even_if_disabled(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
}

}  // namespace

// Java's "Model Properties": its sections, rows, texts and measures (PropertyPanelImGui).
void MeshWorkspace::draw_properties(OpenMesh* m) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {points(8), points(8)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {points(4), points(6)});
    ImGui::SetNextWindowSizeConstraints({points(300), points(200)}, {points(500), points(800)});
    if (ImGui::Begin(kPropertiesPanel, nullptr, ImGuiWindowFlags_NoScrollbar) && m) {
        ImGui::BeginChild("##properties_content");
        ImGui::PushID(m);  // so that what somebody types into belongs to this model
        ImGui::BeginDisabled(m->tool != nullptr);
        const auto section = [&](const char* title, bool& open, void (MeshWorkspace::*draw)(OpenMesh&)) {
            if (foldout(title, open)) {
                ImGui::Spacing();
                (this->*draw)(*m);
            }
            ImGui::Spacing();
        };
        section("Transform", shows_placement_, &MeshWorkspace::draw_placement);
        section("Texture", shows_texture_, &MeshWorkspace::draw_texture);
        if (m->selection.mode() == MeshMode::faces) section("Face Material", shows_face_material_, &MeshWorkspace::draw_face_material);
        section("Shading", shows_shading_, &MeshWorkspace::draw_shading);
        ImGui::EndDisabled();
        ImGui::PopID();
        ImGui::EndChild();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void MeshWorkspace::draw_placement(OpenMesh& m) {
    const auto apply = [&](const char* label, const std::array<float, 9>& placed, const std::string& merge_key) {
        if (finite(placed)) edit(m, label, [&](MeshDocument::Edit& e) { e.file().placed = placed; }, merge_key);
    };
    auto placed = m.file().placed;
    if (axes_row("Position", placed.data(), 0.01f, "%.3f")) apply("Move Model", placed, "model:position");
    if (axes_row("Rotation", placed.data() + 3, 0.5f, "%.1f")) apply("Turn Model", placed, "model:rotation");
    if (axes_row("Scale", placed.data() + 6, 0.01f, "%.3f", 0.1f, 3)) {
        if (gizmo_.uniform) placed[6] = placed[7] = placed[8] = std::clamp(std::max({placed[6], placed[7], placed[8]}), 0.1f, 3.f);
        apply("Resize Model", placed, "model:scale");
    }
    row("Uniform");
    ImGui::Checkbox("##uniform", &gizmo_.uniform);
    ImGui::Spacing();

    ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    for (const auto& [slot, alpha] : {std::pair{ImGuiCol_Button, 0.15f}, {ImGuiCol_ButtonHovered, 0.30f}, {ImGuiCol_ButtonActive, 0.45f}}) {
        dim.w = alpha;
        ImGui::PushStyleColor(slot, dim);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, points(3));
    if (ImGui::Button("Reset", {-1, 0})) {
        apply("Reset Model", {0, 0, 0, 0, 0, 0, 1, 1, 1}, {});
        gizmo_.uniform = true;
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
}

void MeshWorkspace::draw_texture(OpenMesh& m) {
    const auto& own = m.file().own_texture;
    row("Texture");
    if (own && !own->empty()) {
        ImGui::TextUnformatted(m.texture_from.first == own ? m.texture_from.second.c_str() : "texture.omt");
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) {
            edit(m, "Clear Texture", [&](MeshDocument::Edit& e) { e.file().own_texture = std::make_shared<const std::string>(); });
        }
    } else {
        ImGui::TextDisabled("None");
    }
    ImGui::Spacing();
    row("");
    ImGui::BeginDisabled(!pick_picture);
    if (ImGui::Button("Choose Texture...", {-1, 0})) {
        pick_picture({".omt", ".png"}, later_picture(documents_, m, [this](OpenMesh& still, const fs::path& file) {
            attempt(still, [&] {
                if (lower(to_utf8(file.extension())) != ".omt") throw std::runtime_error("The file of a model keeps its texture as an OMT; a PNG does not fit in");
                const auto bytes = read_file(file);
                if (!bytes || !valid_image(load_texture(*bytes))) throw std::runtime_error("Cannot read " + to_utf8(file.filename()));
                const auto texture = std::make_shared<const std::string>(*bytes);
                if (edit(still, "Set Texture", [&](MeshDocument::Edit& e) { e.file().own_texture = texture; })) {
                    still.texture_from = {texture, to_utf8(file.filename())};
                }
            });
        }));
    }
    ImGui::EndDisabled();
    help("Select .OMT or .PNG texture file");
}

void MeshWorkspace::draw_face_material(OpenMesh& m) {
    const std::vector<std::int32_t> faces = live_faces(m, m.selection.chosen());
    if (faces.empty()) {
        ImGui::TextDisabled("No face selected");
        ImGui::Spacing();
        return;
    }
    row("Selection");
    if (faces.size() == 1) ImGui::Text("Face %d", faces.front());
    else ImGui::Text("%d faces", size32(faces.size()));

    const auto mapping = mapping_at(m.model(), faces.front());
    const auto material = mapping ? material_at(m.model(), mapping->map.material_id) : std::nullopt;
    const std::string name = material && !material->name.empty() ? material->name : "Default";
    const bool has_own = name != "Default";
    row("Material");
    ImGui::TextDisabled("%s", name.c_str());

    if (has_own) {
        row("Render Layer");
        ImGui::SetNextItemWidth(-1);
        std::int32_t layer = material->layer;
        if (ImGui::Combo("##layer", &layer, kLayerNames, IM_ARRAYSIZE(kLayerNames)) && layer != material->layer) {
            edit(m, "Change Render Layer", [&](MeshDocument::Edit& e) {
                update_material(e, material->id, [&](MaterialRecord& changed) { changed.layer = layer; });
            });
        }
        help("Opaque: no transparency\nCutout: binary transparency (alpha test)\nTranslucent: full alpha blending");

        row("Auto-resize");
        bool resizes = mapping->map.auto_resize != 0;
        if (ImGui::Checkbox("##resizes", &resizes)) {
            edit(m, "Change Auto-resize", [&](MeshDocument::Edit& e) {
                for (const std::int32_t face : faces) {
                    auto one = mapping_at(e.model(), face);
                    if (!one || (one->map.auto_resize != 0) == resizes) continue;
                    one->map.auto_resize = resizes ? 1 : 0;
                    e.check(med_map_faces(e.model(), &one->map, &one->flags, 1));
                }
                e.check(med_derive(e.model(), e.change()));
            });
        }
        help("When enabled, the editor rescales this face's texture\nto match geometry-derived dimensions on the next edit.\n"
             "Disable to preserve a manually chosen texture size.");
    }
    ImGui::Spacing();

    const auto give = [](MeshDocument::Edit& e, const std::vector<std::int32_t>& to, std::int32_t id) {
        const std::vector<std::int32_t> materials(to.size(), id);
        e.check(med_map_whole(e.model(), to.data(), materials.data(), size32(to.size())));
        e.check(med_derive(e.model(), e.change()));
    };
    ImGui::BeginDisabled(!pick_picture);
    if (ImGui::Button("Assign OMT Texture...")) {
        pick_picture({".omt"}, later_picture(documents_, m, [this, faces, give](OpenMesh& still, const fs::path& file) {
            attempt(still, [&] {
                const std::vector<std::int32_t> live = live_faces(still, faces);
                if (live.empty()) throw std::runtime_error("The chosen faces no longer exist");
                const auto picture = required_picture(file);
                edit(still, "Assign Texture", [&](MeshDocument::Edit& e) {
                    MaterialRecord record;
                    record.id = next_material_id(e.model());
                    record.name = to_utf8(file.filename());
                    const med_material raw = as_med_material(record);
                    e.check(med_set_material(e.model(), &raw));
                    e.file().pictures[record.id] = picture;
                    give(e, live, record.id);
                });
            });
        }));
    }
    ImGui::EndDisabled();
    help("Select an .OMT file to assign as material to the selected face(s)");
    if (has_own) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) edit(m, "Clear Material", [&](MeshDocument::Edit& e) { give(e, faces, 0); });
        help("Revert to default material");
    }

    // It waits for the texture editor (#208).
    ImGui::BeginDisabled();
    ImGui::Button("Edit Texture");
    ImGui::EndDisabled();
    tooltip_even_if_disabled("Texture editor bridge not configured");
    ImGui::BeginDisabled(faces.size() != 1);
    if (ImGui::Button("Add Socket") && !working()) attempt(m, [&] { m.choose_socket(add_socket_on(m, faces.front())); });
    ImGui::EndDisabled();
    tooltip_even_if_disabled(faces.size() != 1 ? "Select exactly one face to place a socket on it"
                                               : "Create an attachment point at this face's center,\nfacing along the face normal. Other models attach to\n"
                                                 "sockets at runtime (accessories, armor, ...).");
    ImGui::Spacing();
}

void MeshWorkspace::draw_shading(OpenMesh& m) {
    ShadingTarget target;
    if (m.selection.mode() == MeshMode::faces && !m.selection.chosen().empty()) {
        target.faces = live_faces(m, m.selection.chosen());
        target.face_mode = !target.faces.empty();
    }
    if (!target.face_mode) target.parts = m.part_places();

    const std::string what = target.face_mode ? std::format("{} selected face(s)", target.faces.size())
                             : !target.parts.empty() ? std::format("{} selected part(s)", target.parts.size()) : "the whole model";
    ImGui::TextDisabled("Applies to %s", what.c_str());
    const ImVec2 half{(ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2, 0};

    const auto shade = [&](bool smooth, const char* label) {
        edit(m, label, [&](MeshDocument::Edit& e) {
            if (target.face_mode) {
                e.check(med_shade_faces(e.model(), target.faces.data(), size32(target.faces.size()), smooth ? 1 : 0, e.change()));
            } else {
                e.check(med_shade_parts(e.model(), target.part_data(), target.part_count(), smooth ? 1 : 0, e.change()));
            }
        });
    };
    if (ImGui::Button("Shade Smooth", half)) shade(true, "Shade Smooth");
    ImGui::SameLine();
    if (ImGui::Button("Shade Flat", half)) shade(false, "Shade Flat");
    ImGui::SetNextItemWidth(half.x);
    ImGui::DragFloat("##angle", &smooth_angle_, 0.5f, 0.f, 180.f, "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    if (ImGui::Button("Shade Auto Smooth", half)) {
        edit(m, "Shade Auto Smooth", [&](MeshDocument::Edit& e) {
            e.check(med_shade_auto(e.model(), target.part_data(), target.part_count(), target.face_data(), target.face_count(), smooth_angle_, e.change()));
        });
    }

    const bool edge_mode = m.selection.mode() == MeshMode::edges;
    const std::vector<float> edges = edge_mode ? edge_positions(m) : std::vector<float>{};
    ImGui::BeginDisabled(!edge_mode || edges.empty());
    if (ImGui::Button("Mark Sharp", half)) {
        edit(m, "Mark Sharp", [&](MeshDocument::Edit& e) {
            e.check(med_mark_sharp(e.model(), nullptr, 0, edges.data(), size32(edges.size() / 6), 1, e.change()));
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Sharp", half)) {
        edit(m, "Clear Sharp", [&](MeshDocument::Edit& e) {
            e.check(med_mark_sharp(e.model(), nullptr, 0, edges.data(), size32(edges.size() / 6), 0, e.change()));
        });
    }
    ImGui::EndDisabled();
    if (edges.empty()) tooltip_even_if_disabled("Select edges to mark or clear them sharp");

    if (ImGui::Button("Clear All Sharp", half)) {
        // med_clear_sharp has no face list: clear the chosen parts, or the whole model.
        const std::vector<std::int32_t> parts = m.part_places();
        edit(m, "Clear All Sharp", [&](MeshDocument::Edit& e) {
            e.check(med_clear_sharp(e.model(), parts.empty() ? nullptr : parts.data(), size32(parts.size()), e.change()));
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Custom Normals", half)) {
        edit(m, "Clear Custom Normals", [&](MeshDocument::Edit& e) {
            e.check(med_clear_custom_normals(e.model(), target.part_data(), target.part_count(), target.face_data(), target.face_count(), e.change()));
        });
    }
}

}  // namespace mason::editor
