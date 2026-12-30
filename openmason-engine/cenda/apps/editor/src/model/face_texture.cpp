#include "model/face_texture.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace mason::editor {

using paint::Pixels;
using paint::TextureDocument;

namespace {

constexpr float kPixelsPerUnit = 16;
constexpr int kLeast = 4, kMost = 256, kUnknownSize = 16;
constexpr paint::Color kGray = 0xFFCCCCCCu;  // a face without a texture

std::int32_t size32(std::size_t n) { return static_cast<std::int32_t>(n); }

int even(int pixels) { return (std::clamp(pixels, kLeast, kMost) + 1) & ~1; }

std::vector<co_face_mapping> mappings(const med_model* model, std::vector<std::int32_t>* flags = nullptr) {
    std::vector<co_face_mapping> out(static_cast<std::size_t>(std::max(0, med_mappings(model, nullptr, nullptr, 0))));
    if (flags) flags->resize(out.size());
    med_mappings(model, out.data(), flags ? flags->data() : nullptr, size32(out.size()));
    return out;
}

// x, y, z of each corner.
std::vector<float> outline(med_model* model, std::int32_t face) {
    const std::int32_t faces = med_face_outlines(model);
    if (face < 0 || face >= faces) return {};
    const float* xyz = nullptr;
    const std::int32_t* at = nullptr;
    med_floats(model, &xyz);
    med_results(model, &at);
    const auto from = xyz + at[face];
    return {from, from + at[faces + 1 + face] * 3};
}

// These faces keep the size their textures have.
void keep_sizes(MeshDocument::Edit& e, const std::vector<std::int32_t>& faces) {
    std::vector<std::int32_t> flags;
    std::vector<co_face_mapping> all = mappings(e.model(), &flags);
    for (co_face_mapping& m : all) {
        if (std::ranges::contains(faces, m.face_id)) m.auto_resize = 0;
    }
    e.check(med_map_faces(e.model(), all.data(), flags.data(), size32(all.size())));
}

bool same(const Pixels& a, const std::shared_ptr<const MeshPicture>& b) {
    return b && a.width() == b->image.width && a.height() == b->image.height &&
           std::memcmp(a.all().data(), b->image.pixels.data(), b->image.pixels.size()) == 0;
}

std::array<float, 4> region(const med_model* model, std::int32_t face) {
    const auto m = mapping_at(model, face);
    return m ? std::array{m->map.u0, m->map.v0, m->map.u1, m->map.v1} : std::array{0.f, 0.f, 1.f, 1.f};
}

paint::MaskPtr mask_of(med_model* model, std::int32_t face, int width, int height) {
    const std::vector<float> polygon = face_polygon(model, face);
    if (polygon.empty()) return nullptr;
    const auto half = polygon.begin() + static_cast<std::ptrdiff_t>(polygon.size() / 2);
    return paint::PolygonMask::of_region(width, height, region(model, face), {polygon.begin(), half}, {half, polygon.end()});
}

std::shared_ptr<TextureDocument> document_of(med_model* model, std::int32_t face, std::int32_t material, Pixels pixels) {
    paint::MaskPtr mask = mask_of(model, face, pixels.width(), pixels.height());
    return TextureDocument::of_face(std::move(pixels), face, material, region(model, face), std::move(mask));
}

// The face shows this from now on, but nothing beside its outline.
void give_picture(MeshDocument::Edit& e, std::int32_t face, std::int32_t material, const Pixels& pixels) {
    show_material(e, {face}, material);
    e.file().pictures[material] = picture_of(*document_of(e.model(), face, material, pixels)->layers().composite());
}

std::string own_name(std::int32_t face) { return "Face " + std::to_string(face); }

void give_own_texture(MeshDocument::Edit& e, std::int32_t face) {
    const auto mapping = mapping_at(e.model(), face);
    auto material = mapping ? material_at(e.model(), mapping->map.material_id) : std::nullopt;
    const auto size = face_texture_size(e.model(), face);
    if (!material || material->is_default()) {
        MaterialRecord made;
        made.id = next_material_id(e.model());
        made.name = own_name(face);
        set_material(e, made);
        const auto [width, height] = size.value_or(std::array{kUnknownSize, kUnknownSize});
        return give_picture(e, face, made.id, Pixels(width, height, kGray));
    }
    const auto shown = e.file().pictures.find(material->id);
    const auto picture = shown == e.file().pictures.end() ? nullptr : shown->second;
    const bool shared = std::ranges::count(mappings(e.model()), material->id, &co_face_mapping::material_id) > 1;
    if (shared) {
        material->id = next_material_id(e.model());
        material->name = own_name(face);
        set_material(e, *material);
        if (!picture) return show_material(e, {face}, material->id);
    }
    if (!picture) return;
    Pixels pixels = paint::pixels_of(picture->image);
    const bool resizes = size && mapping->map.auto_resize && *size != std::array{pixels.width(), pixels.height()};
    if (resizes) pixels = pixels.resized((*size)[0], (*size)[1]);
    if (shared || resizes) give_picture(e, face, material->id, pixels);
}

}  // namespace

// ---- Materials

std::vector<MaterialRecord> materials_of(const med_model* model) {
    std::vector<MaterialRecord> out;
    for (std::int32_t i = 0; i < med_material_count(model); ++i) {
        med_material m{};
        if (med_material_at(model, i, &m) != MED_OK) continue;
        out.push_back({m.id, m.texture, m.layer, m.emissive != 0, m.tint, m.has_base ? std::optional(std::to_array(m.base)) : std::nullopt, m.name ? m.name : ""});
    }
    return out;
}

std::optional<MaterialRecord> material_at(const med_model* model, std::int32_t id) {
    const auto all = materials_of(model);
    const auto it = std::ranges::find(all, id, &MaterialRecord::id);
    return it == all.end() ? std::nullopt : std::optional(*it);
}

void set_material(MeshDocument::Edit& e, const MaterialRecord& material) {
    med_material m{};
    m.id = material.id;
    m.texture = material.texture;
    m.layer = material.layer;
    m.emissive = material.emissive;
    m.tint = material.tint;
    m.has_base = material.base.has_value();
    std::ranges::copy(material.base.value_or(std::array{1.f, 1.f, 1.f, 1.f}), m.base);
    m.name = material.name.c_str();
    e.check(med_set_material(e.model(), &m));
}

std::int32_t next_material_id(const med_model* model, std::int32_t first) {
    std::int64_t next = first;
    for (std::int32_t i = 0; i < med_material_count(model); ++i) {
        med_material m{};
        if (med_material_at(model, i, &m) == MED_OK) next = std::max(next, static_cast<std::int64_t>(m.id) + 1);
    }
    if (next > std::numeric_limits<std::int32_t>::max()) throw std::runtime_error("No material id is left");
    return static_cast<std::int32_t>(next);
}

std::vector<MappingRecord> mappings_of(const med_model* model) {
    std::vector<std::int32_t> flags;
    const auto all = mappings(model, &flags);
    std::vector<MappingRecord> out;
    out.reserve(all.size());
    for (std::size_t i = 0; i < all.size(); ++i) out.push_back({all[i], flags[i]});
    return out;
}

std::optional<MappingRecord> mapping_at(const med_model* model, std::int32_t face) {
    std::vector<std::int32_t> flags;
    const auto all = mappings(model, &flags);
    const auto it = std::ranges::find(all, face, &co_face_mapping::face_id);
    if (it == all.end()) return std::nullopt;
    return MappingRecord{*it, flags[static_cast<std::size_t>(it - all.begin())]};
}

void show_material(MeshDocument::Edit& e, const std::vector<std::int32_t>& faces, std::int32_t material) {
    const std::vector<std::int32_t> materials(faces.size(), material);
    e.check(med_map_whole(e.model(), faces.data(), materials.data(), size32(faces.size())));
    e.check(med_derive(e.model(), e.change()));
}

// ---- A face's texture

std::shared_ptr<const MeshPicture> picture_of(const Pixels& p) {
    auto out = std::make_shared<MeshPicture>();
    out->png = paint::write_png(p);
    out->image.width = p.width();
    out->image.height = p.height();
    out->image.pixels.resize(p.all().size() * 4);
    std::memcpy(out->image.pixels.data(), p.all().data(), out->image.pixels.size());
    return out;
}

std::optional<std::array<int, 2>> face_texture_size(med_model* model, std::int32_t face) { return face_texture_size(outline(model, face)); }

std::vector<std::vector<float>> face_outlines(med_model* model) {
    const std::int32_t faces = med_face_outlines(model);
    const float* xyz = nullptr;
    const std::int32_t* at = nullptr;
    med_floats(model, &xyz);
    med_results(model, &at);
    std::vector<std::vector<float>> out;
    for (std::int32_t f = 0; f < faces; ++f) out.emplace_back(xyz + at[f], xyz + at[f] + at[faces + 1 + f] * 3);
    return out;
}

std::optional<std::array<int, 2>> face_texture_size(const std::vector<float>& xyz) {
    float size[2] = {};
    if (xyz.size() < 9 || med_polygon_size(xyz.data(), size32(xyz.size() / 3), size) != MED_OK) return std::nullopt;
    return std::array{even(paint::java_round(size[0] * kPixelsPerUnit)), even(paint::java_round(size[1] * kPixelsPerUnit))};
}

std::vector<float> face_polygon(med_model* model, std::int32_t face) {
    if (const std::int32_t corners = med_face_in_region(model, face); corners > 0) {
        const float* xy = nullptr;
        med_floats(model, &xy);
        return {xy, xy + corners * 2};
    }
    const std::vector<float> xyz = outline(model, face);
    std::vector<float> flat(xyz.size() / 3 * 2);
    if (xyz.size() < 9 || med_flatten_polygon(xyz.data(), size32(xyz.size() / 3), flat.data()) != MED_OK) return {};
    return flat;
}

std::shared_ptr<TextureDocument> edit_face_texture(MeshDocument& model, std::int32_t face) {
    if (!std::ranges::contains(model.derived<std::int32_t>(CO_MESH_A_FACE_IDS), face)) throw std::runtime_error("The face no longer exists");
    model.edit("Edit Texture", [&](MeshDocument::Edit& e) { give_own_texture(e, face); });
    const std::int32_t material = mapping_at(model.model(), face)->map.material_id;
    const auto picture = model.file().pictures.find(material);
    const bool empty = picture == model.file().pictures.end();
    return document_of(model.model(), face, material, empty ? Pixels(kUnknownSize, kUnknownSize) : paint::pixels_of(picture->second->image));
}

// ---- One that is not open

std::vector<std::int32_t> create_face_textures(MeshDocument& model, const std::vector<NewFaceTexture>& faces) {
    constexpr std::int32_t kFirst = 100;  // that the Java editor gives here
    std::vector<std::int32_t> ids, materials;
    model.edit("Create Face Textures (" + std::to_string(faces.size()) + " faces)", [&](MeshDocument::Edit& e) {
        for (const NewFaceTexture& f : faces) {
            MaterialRecord m;
            m.id = next_material_id(e.model(), kFirst);
            m.name = own_name(f.face);
            set_material(e, m);
            e.file().pictures[m.id] = picture_of(Pixels(f.width, f.height, f.color));
            ids.push_back(f.face), materials.push_back(m.id);
        }
        e.check(med_map_whole(e.model(), ids.data(), materials.data(), size32(ids.size())));
        keep_sizes(e, ids);
        e.check(med_derive(e.model(), e.change()));
    });
    return materials;
}

void paint_material(MeshDocument& model, const std::string& label, std::int32_t material, const Pixels& pixels) {
    model.edit(label, [&](MeshDocument::Edit& e) { e.file().pictures[material] = picture_of(pixels); });
}

bool resize_face_texture(MeshDocument& model, std::int32_t face, int width, int height) {
    const std::int32_t material = mapping_at(model.model(), face)->map.material_id;
    const auto& image = model.file().pictures.at(material)->image;
    const bool other = image.width != width || image.height != height;
    model.edit("Resize Face Texture (face " + std::to_string(face) + ")", [&](MeshDocument::Edit& e) {
        if (other) {
            e.file().pictures[material] = picture_of(paint::pixels_of(e.file().pictures.at(material)->image).resized(width, height));
            show_material(e, {face}, material);
        }
        keep_sizes(e, {face});
    });
    return other;
}

// ---- An open face

PaintedFace::PaintedFace(const std::shared_ptr<MeshDocument>& model, std::int32_t face, std::shared_ptr<TextureDocument> texture)
    : model_(model), texture_(std::move(texture)), face_(face), material_(texture_->face()->material), has_(picture(*model)), first_(has_),
      first_shown_(texture_->layers().composite()), given_(texture_->revision()), shown_(given_) {
    model->seal();  // what is painted now is a step of its own
}

std::shared_ptr<const MeshPicture> PaintedFace::picture(const MeshDocument& m) const {
    const auto it = m.file().pictures.find(material_);
    return it == m.file().pictures.end() ? nullptr : it->second;
}

bool PaintedFace::behind() const {
    const auto m = model();
    return m && picture(*m) != has_;
}

// The material is this face's alone, so it is known by that.
bool PaintedFace::find_face(const MeshDocument& m) {
    if (looked_ == m.revision()) return true;
    const auto all = mappings(m.model());
    const auto shows = [&](const co_face_mapping& f) { return f.material_id == material_; };
    if (std::ranges::none_of(all, [&](const co_face_mapping& f) { return f.face_id == face_ && shows(f); })) {
        const auto it = std::ranges::find_if(all, shows);
        if (it == all.end()) return false;
        texture_->set_face_number(face_ = it->face_id);
    }
    looked_ = m.revision();
    return true;
}

PaintedFace::Now PaintedFace::follow(bool painting) {
    const auto m = model();
    if (!m || !find_face(*m)) return Now::gone;
    if (const auto shows = picture(*m); shows != has_) {
        if (!shows) return Now::gone;
        has_ = shows;
        go_along();
        given_ = shown_ = texture_->revision();
        return Now::same;
    }
    const auto now = texture_->layers().composite();
    if (now->revision() == given_) return Now::same;
    if (painting || m->busy()) return std::exchange(shown_, now->revision()) == now->revision() ? Now::same : Now::live;
    const bool other = give(*m, *now);
    given_ = shown_ = now->revision();
    return other ? Now::same : Now::live;
}

bool PaintedFace::is(const Pixels& now, const std::shared_ptr<const MeshPicture>& picture) const {
    return same(now, picture) || (picture && picture == first_ && now.all() == first_shown_->all());
}

// False: the model has this picture.
bool PaintedFace::give(MeshDocument& m, const Pixels& now) {
    const bool goes_on = m.revision() == painted_ && m.history().dirty();
    if (goes_on && is(now, began_)) {
        m.history().undo();
        painted_ = -1;
    } else if (is(now, has_)) {
        return false;
    } else {
        m.edit("Paint Face " + std::to_string(face_), [&](MeshDocument::Edit& e) { e.file().pictures[material_] = picture_of(now); },
               "paint-" + std::to_string(material_));
        if (!goes_on) began_ = has_;
        painted_ = m.revision();
    }
    has_ = picture(m);
    return true;
}

void PaintedFace::go_along() {
    History& steps = texture_->history();
    const auto arrived = [&] { return is(*texture_->layers().composite(), has_); };
    const auto walk = [&](bool (History::*on)(), bool (History::*back)()) {
        int n = 0;
        while ((steps.*on)()) {
            ++n;
            if (arrived()) return true;
        }
        while (n-- > 0) (steps.*back)();
        return false;
    };
    if (arrived() || walk(&History::undo, &History::redo) || walk(&History::redo, &History::undo)) return;
    replace(paint::pixels_of(has_->image));
    first_ = has_;
    first_shown_ = texture_->layers().composite();
}

void PaintedFace::replace(Pixels pixels) {
    med_model* const m = model()->model();
    paint::MaskPtr mask = mask_of(m, face_, pixels.width(), pixels.height());
    texture_->replace_face(std::move(pixels), region(m, face_), std::move(mask));
}

bool PaintedFace::resize(int width, int height) {
    const auto m = model();
    if (!m || (width == texture_->width() && height == texture_->height())) return false;
    const Pixels resized = texture_->layers().composite()->resized(width, height);
    m->edit("Resize Face Texture", [&](MeshDocument::Edit& e) { give_picture(e, face_, material_, resized); });
    replace(resized);
    has_ = picture(*m);
    given_ = shown_ = texture_->revision();
    return true;
}

}  // namespace mason::editor
