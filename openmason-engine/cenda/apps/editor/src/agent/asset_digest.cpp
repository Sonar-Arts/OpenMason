#include "agent/asset_digest.hpp"

#include "agent/args.hpp"
#include "asset/container.hpp"
#include "model/model_asset.hpp"

#include <algorithm>
#include <list>
#include <mutex>

namespace mason::editor::agent {

namespace om = cenda::omformat::omo;
using asset::AssetState;
using asset::Blob;
using cenda::omformat::RgbaImage;

namespace {

std::string listed(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& n : names) out += (out.empty() ? "" : ", ") + n;
    return "[" + out + "]";
}

template <typename Row, typename Content>
std::vector<std::string> names_with(const std::vector<Row>& rows, const Content& content) {
    std::vector<std::string> out;
    for (const Row& r : rows) {
        if (content(r)) out.push_back(r.name);
    }
    return out;
}

struct Look {
    std::string state, variant;
};
Look look_of(const Value& args) { return {text_of(args, "state").value_or(""), text_of(args, "variant").value_or("")}; }

// What a file shows in this look. Throws Refusal.
Blob content_of(const AssetContainer& c, const AssetState& s, const Look& look) {
    if (!look.variant.empty()) {
        const auto has = [](const asset::Variant& v) { return static_cast<bool>(v.model); };
        const auto at = std::ranges::find(s.variants, look.variant, &asset::Variant::name);
        if (at == s.variants.end() || !has(*at)) throw Refusal("unknown variant '" + look.variant + "' — available: " + listed(names_with(s.variants, has)));
        return at->model.bytes;
    }
    if (look.state.empty()) return s.main(c);
    const auto has = [](const asset::State& state) { return static_cast<bool>(state.content); };
    const auto at = std::ranges::find(s.states, look.state, &asset::State::name);
    if (at != s.states.end() && has(*at)) return at->content.bytes;
    const std::string there = listed(names_with(s.states, has));
    throw Refusal(c.states.own() ? "unknown state '" + look.state + "' — available: " + there
                                 : "state '" + look.state + "' has no model override — states with models: " + there);
}

template <typename T>
std::span<const T> array_of(med_model* m, std::int32_t which) {
    const void* data = nullptr;
    const std::int64_t n = med_array(m, which, &data);
    return n > 0 ? std::span(static_cast<const T*>(data), static_cast<std::size_t>(n)) : std::span<const T>();
}

// A part's triangles count; the corners they name may lie among those of another one.
AssetDigest::Part part_of(const om::Part& p, const om::Mesh& mesh) {
    const std::vector<float>& positions = *mesh.vertices;
    static const std::vector<std::int32_t> none;
    const std::vector<std::int32_t>&indices = mesh.indices ? *mesh.indices : none, &faces = mesh.triangle_to_face_id ? *mesh.triangle_to_face_id : none;
    const auto from = static_cast<std::size_t>(std::max(p.index_start, 0));
    const std::size_t count = std::min(static_cast<std::size_t>(std::max(p.index_count, 0)), indices.size() - std::min(from, indices.size()));
    std::map<std::int32_t, std::int32_t> taken;
    std::vector<float> own;
    std::vector<std::int32_t> corners, ids;
    for (std::size_t i = 0; i < count; ++i) {
        const std::int32_t v = indices[from + i];
        if (v < 0 || static_cast<std::size_t>(v) * 3 + 2 >= positions.size()) {
            corners.push_back(-1);  // the importer drops the triangle
            continue;
        }
        const auto [at, fresh] = taken.try_emplace(v, static_cast<std::int32_t>(taken.size()));
        if (fresh) own.insert(own.end(), positions.begin() + v * 3, positions.begin() + v * 3 + 3);
        corners.push_back(at->second);
    }
    for (std::size_t t = from / 3; t < from / 3 + count / 3; ++t) ids.push_back(t < faces.size() ? faces[t] : static_cast<std::int32_t>(t));

    Polygons polygons = polygons_of(p.name, {own, {}, corners, ids});
    AssetDigest::Part out{p.id, p.name, p.parent_id, p.visible, {}, {}, {}, {}, std::move(polygons.winding)};
    med_model* const m = polygons.mesh.get();
    const auto welded = array_of<float>(m, MED_POSITIONS);
    const auto face_ids = array_of<std::int32_t>(m, MED_FACE_IDS), offsets = array_of<std::int32_t>(m, MED_LOOP_OFFSETS), loops = array_of<std::int32_t>(m, MED_LOOP_VERTICES);
    out.positions.assign(welded.begin(), welded.end());
    for (std::size_t f = 0; f < face_ids.size(); ++f) {
        const auto loop = loops.subspan(static_cast<std::size_t>(offsets[f]), static_cast<std::size_t>(offsets[f + 1] - offsets[f]));
        out.faces.push_back({face_ids[f], {loop.begin(), loop.end()}});
    }
    std::ranges::sort(out.faces, {}, &AssetDigest::Face::id);
    for (std::size_t i = 0; i < welded.size(); ++i) {
        float &low = out.low[i % 3], &high = out.high[i % 3];
        low = i < 3 ? welded[i] : std::min(low, welded[i]);
        high = i < 3 ? welded[i] : std::max(high, welded[i]);
    }
    return out;
}

DigestPtr digest(GameAsset a, const std::string& file, const Look& look) {
    const AssetContainer& c = *a.container;
    if (!look.variant.empty() && !c.variants.there()) throw Refusal(c.name + " assets have no variants — omit 'variant'");
    const AssetState s = asset::read_container(c, std::as_bytes(std::span(file)), a.shown());
    auto out = std::make_shared<AssetDigest>();
    out->asset = std::move(a);
    out->state = look.state, out->variant = look.variant;
    out->model = s.model;
    out->bytes = content_of(c, s, look);
    if (!s.model) return out;
    out->omo = om::read(std::as_bytes(std::span(*out->bytes)));
    if (out->omo.face_textures) {
        for (const om::FaceMapping& m : out->omo.face_textures->mappings) out->mappings[m.face_id] = m;
    }
    if (!out->omo.mesh || !out->omo.mesh->vertices || out->omo.mesh->vertices->empty()) return out;
    std::vector<om::Part> parts = out->omo.parts;
    if (parts.empty()) {
        om::Part whole;
        whole.id = whole.name = "model";
        whole.index_count = static_cast<std::int32_t>(out->omo.mesh->indices ? out->omo.mesh->indices->size() : 0);
        parts.push_back(std::move(whole));
    }
    for (const om::Part& p : parts) out->parts.push_back(part_of(p, *out->omo.mesh));
    return out;
}

// The last ones, the latest first.
class Kept {
public:
    struct Key {
        std::string file;
        fs::file_time_type written;
        std::uintmax_t size;
        std::string state, variant;
        bool operator==(const Key&) const = default;
    };
    DigestPtr find(const Key& key) {
        const std::lock_guard lock(mutex_);
        const auto at = std::ranges::find(all_, key, &std::pair<Key, DigestPtr>::first);
        if (at == all_.end()) return nullptr;
        all_.splice(all_.begin(), all_, at);
        return at->second;
    }
    void keep(Key key, DigestPtr d) {
        constexpr std::size_t kMost = 8;
        const std::lock_guard lock(mutex_);
        all_.emplace_front(std::move(key), std::move(d));
        if (all_.size() > kMost) all_.pop_back();
    }

private:
    std::mutex mutex_;
    std::list<std::pair<Key, DigestPtr>> all_;
};

}  // namespace

const AssetDigest::Part& AssetDigest::part(const std::string& given, const std::string& list_tool) const {
    const std::string wanted = lower(given);
    const auto at = std::ranges::find_if(parts, [&](const Part& p) { return lower(p.name) == wanted || lower(p.id) == wanted; });
    if (at != parts.end()) return *at;
    std::vector<std::string> known;
    for (const Part& p : parts) known.push_back(p.name);
    throw unknown_entity("part", given, known, list_tool);
}

const std::vector<om::Material>& AssetDigest::materials() const {
    static const std::vector<om::Material> none;
    return omo.face_textures ? omo.face_textures->materials : none;
}

RgbaImage AssetDigest::picture_of(int material) const {
    const auto at = std::ranges::find(materials(), material, &om::Material::material_id);
    if (at == materials().end()) {
        std::vector<std::string> known;
        for (const om::Material& m : materials()) known.push_back(std::to_string(m.material_id));
        throw Refusal("unknown material id " + std::to_string(material) + " — known: " + listed(known));
    }
    const om::Image* const png = at->texture_file ? omo.image(*at->texture_file) : nullptr;
    if (!png) throw Refusal("material " + std::to_string(material) + " has no embedded texture");
    RgbaImage out;
    if (!cenda::omformat::decode_image(png->data, out)) throw Refusal("embedded texture is not a decodable PNG");
    return out;
}

RgbaImage AssetDigest::picture(std::optional<int> material, const std::string& summary_tool) const {
    if (!material && model && materials().size() > 1) {
        constexpr std::size_t kMost = 12;
        std::vector<int> ids;
        for (const om::Material& m : materials()) ids.push_back(m.material_id);
        std::ranges::sort(ids);
        std::vector<std::string> some;
        for (std::size_t i = 0; i < std::min(ids.size(), kMost); ++i) some.push_back(std::to_string(ids[i]));
        throw Refusal("asset has " + std::to_string(ids.size()) + " materials — pass 'material' (ids: " + listed(some) +
                      (ids.size() > kMost ? " …+" + std::to_string(ids.size() - kMost) : "") + "; see " + summary_tool + ")");
    }
    if (!material && materials().size() == 1) material = materials().front().material_id;
    if (material) return picture_of(*material);
    const std::string_view omt = model ? std::string_view(reinterpret_cast<const char*>(omo.texture.data()), omo.texture.size()) : std::string_view(*bytes);
    if (omt.empty()) throw Refusal("asset has no default texture archive");
    RgbaImage out = load_texture(omt);
    if (out.width <= 0) throw Refusal("the texture of the asset shows nothing");
    return out;
}

DigestPtr digest_of(const AssetScope& s, const Value& args) {
    static Kept kept;
    const std::string name = need_text(args, "asset");
    const Look look = look_of(args);
    GameAsset a = s.main.run([&] { return asset_named(s, name); });
    if (a.file.empty()) {  // in the plugin, which is the editor's thread's
        const std::string file = s.main.run([&] { return bytes_of(s, a); });
        return digest(std::move(a), file, look);
    }
    std::error_code e;
    const Kept::Key key{a.shown(), fs::last_write_time(a.file, e), fs::file_size(a.file, e), look.state, look.variant};
    if (DigestPtr d = kept.find(key)) return d;
    const std::string file = bytes_of(s, a);
    DigestPtr d = digest(std::move(a), file, look);
    kept.keep(key, d);
    return d;
}

AssetModel model_of(const AssetScope& s, const Value& args) {
    const std::string name = need_text(args, "asset");
    const Look look = look_of(args);
    return s.main.run([&]() -> AssetModel {
        GameAsset a = asset_named(s, name);
        const AssetContainer& c = *a.container;
        if (!look.variant.empty() && !c.variants.there()) throw Refusal(c.name + " assets have no variants");
        const std::string file = bytes_of(s, a);
        const AssetState state = asset::read_container(c, std::as_bytes(std::span(file)), a.shown());
        if (!state.model) {
            throw Refusal("asset_has_no_model: '" + a.id + "' is texture-only — use " + s.name_of("texture_export") + " / " + s.name_of("texture_describe"));
        }
        Blob omo = content_of(c, state, look);
        return {std::move(a), std::move(omo)};
    });
}

}  // namespace mason::editor::agent
