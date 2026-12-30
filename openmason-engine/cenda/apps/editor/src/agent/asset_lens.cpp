// What a game's assets are, read from their files; nothing of them is changed. The Java plugin's AssetLensService.
#include "agent/args.hpp"
#include "agent/asset_digest.hpp"
#include "agent/json_text.hpp"
#include "agent/model_desk.hpp"
#include "agent/pixel_text.hpp"
#include "agent/ui_picture.hpp"
#include "asset/container.hpp"
#include "asset/container_layout.hpp"
#include "paint/texture_document.hpp"

#include <algorithm>
#include <set>

namespace mason::editor::agent {

namespace om = cenda::omformat::omo;
using cenda::omformat::RgbaImage;

namespace {

Fields about(const AssetDigest& d) {
    Fields out;
    out.add("id", d.asset.id).unless_empty("state", d.state).unless_empty("variant", d.variant);
    return out;
}

const AssetDigest& need_mesh(const AssetScope& s, const AssetDigest& d) {
    if (d.model) return d;
    throw Refusal("asset_has_no_model: '" + d.asset.id + "' is texture-only — use " + s.name_of("texture_describe") + " / " + s.name_of("texture_export"));
}

std::string size_text(int width, int height) { return std::to_string(width) + "x" + std::to_string(height); }

// "asset_describe" and "asset_export": "asset_describe/export".
std::string both(const std::string& a, const std::string& b) {
    const std::size_t word = a.rfind('_') + 1;  // npos + 1 is 0
    return a + "/" + (b.starts_with(a.substr(0, word)) ? b.substr(word) : b);
}

// ---- list

std::int64_t size_of(const AssetScope& s, const GameAsset& a) {
    std::error_code e;
    if (a.file.empty()) return static_cast<std::int64_t>(bytes_of(s, a).size());
    const auto n = fs::file_size(a.file, e);
    return e ? 0 : static_cast<std::int64_t>(n);
}

Reply list(const AssetScope& s, const Value& args) {
    constexpr int kUsual = 50, kMost = 200;
    const AssetContainer* only = nullptr;
    if (const auto kind = text_of(args, "kind")) {
        std::vector<std::string> known;
        for (const AssetContainer* c : s.containers) {
            known.push_back(c->id);
            if (c->id == lower(asset::trimmed(*kind))) only = c;
        }
        if (!only) throw invalid_choice("kind", *kind, known);
    }
    const int limit = std::clamp(int_or(args, "limit", kUsual), 1, kMost), offset = int_or(args, "offset", 0);
    const std::string words = text_of(args, "query").value_or(""), type = text_of(args, "type").value_or("");
    return s.main.run([&]() -> Reply {
        const AssetCatalog catalog(s.desk, s.containers, flag_or(args, "refresh", false));
        const std::vector<const GameAsset*> found = catalog.search(words, only, type);
        const int total = static_cast<int>(found.size());
        Array rows;
        for (int i = std::max(offset, 0); i < total && static_cast<int>(rows.size()) < limit; ++i) {
            const GameAsset& a = *found[static_cast<std::size_t>(i)];
            rows.push_back(Object{{"id", a.id}, {"name", a.name}, {"kind", a.container->id}, {"type", a.type}, {"folder", a.folder()}, {"sizeBytes", size_of(s, a)}});
        }
        const bool more = total > offset + static_cast<int>(rows.size());
        return Object{{"assets", std::move(rows)}, {"total", total}, {"truncated", more}};
    });
}

// ---- manifest

Value inventory_of(const AssetContainer& c, const asset::AssetState& a) {
    const auto names = [](const auto& rows) {
        Array out;
        for (const auto& r : rows) out.push_back(r.name);
        return out;
    };
    Object out{{"modelBearing", a.model}, {"states", names(a.states)}};
    if (c.variants.there()) out.emplace_back("variants", names(a.variants));
    if (!asset::key_of(c.fields, "$defaultState").empty()) {
        out.emplace_back("defaultState", a.states.empty() ? Value() : Value(a.states[static_cast<std::size_t>(a.default_state)].name));
    }
    std::set<std::string> events;
    for (const asset::Sound& sound : a.sounds) events.insert(sound.event);
    out.emplace_back("sounds", Array(events.begin(), events.end()));
    return out;
}

Reply manifest(const AssetScope& s, const Value& args) {
    const std::string name = need_text(args, "asset");
    return s.main.run([&]() -> Reply {
        const GameAsset a = asset_named(s, name);
        const AssetContainer& c = *a.container;
        const std::string file = bytes_of(s, a);
        asset::AssetState state = asset::read_container(c, std::as_bytes(std::span(file)), a.shown());
        const Value read = parse_json(*state.manifest_text).value_or(Value());
        const Value inventory = inventory_of(c, state);
        std::vector<Value> told;
        if (asset::Forms* const forms = s.desk.forms(); forms && forms->tells(c.id, "manifest")) {
            forms->load(c, state);
            forms->write(c, state);
            told = forms->tell(c, "manifest", {read, state.manifest}, state);
        }
        Fields out;
        out.add("id", a.id).add("kind", c.id).add("file", a.shown()).add("manifest", told.empty() ? read : std::move(told[0])).add("inventory", inventory);
        if (told.size() > 1 && told[1].object()) {
            for (auto& [key, v] : *told[1].object()) out.add(key, std::move(v));
        }
        return out;
    });
}

// ---- mesh_summary

Array material_rows(const AssetDigest& d) {
    Array out;
    for (const om::Material& m : d.materials()) {
        Fields row;
        row.add("id", m.material_id).maybe("name", m.name);
        std::string size = "unreadable";
        try {
            const RgbaImage picture = d.picture_of(m.material_id);
            size = size_text(picture.width, picture.height);
        } catch (const Refusal&) {
            // That is what it says.
        }
        row.add("size", size).maybe("renderLayer", m.render_layer);
        if (m.emissive) row.add("emissive", true);
        out.push_back(row);
    }
    return out;
}

Reply mesh_summary(const AssetScope& s, const Value& args) {
    const DigestPtr d = digest_of(s, args);
    Fields out = about(*d);
    out.add("modelBearing", d->model);
    if (!d->model) {
        return out.add("note", "texture-only asset — no mesh; use " + both(s.name_of("texture_describe"), s.name_of("texture_export")));
    }
    const auto count = [](const auto& list) { return static_cast<int>(list ? list->size() : 0); };
    const om::Mesh mesh = d->omo.mesh.value_or(om::Mesh{});
    out.maybe("uvMode", mesh.uv_mode);
    std::set<int> faces;
    Array parts;
    for (const AssetDigest::Part& p : d->parts) {
        for (const AssetDigest::Face& f : p.faces) faces.insert(f.id);
        Fields row;
        row.add("name", p.name).add("id", p.id).maybe("parent", p.parent).add("visible", p.visible).add("faces", static_cast<int>(p.faces.size()));
        parts.push_back(row.add("bboxMin", round3(p.low)).add("bboxMax", round3(p.high)));
    }
    out.add("totals", Object{{"parts", static_cast<int>(d->parts.size())}, {"vertices", count(mesh.vertices) / 3}, {"triangles", count(mesh.indices) / 3},
                             {"faces", static_cast<int>(faces.size())}, {"materials", static_cast<int>(d->materials().size())}});
    out.add("parts", std::move(parts)).add("materials", material_rows(*d));
    Array sockets;
    for (const om::AttachmentPoint& a : d->omo.attachment_points) sockets.push_back(a.name);
    if (!sockets.empty()) out.add("attachmentPoints", std::move(sockets));
    return out;
}

// ---- face_data

Value vec4(const std::array<float, 3>& v) { return Array{round4(v[0]), round4(v[1]), round4(v[2])}; }

Value face_row(const AssetDigest& d, const AssetDigest::Part& p, const AssetDigest::Face& f) {
    Array loop;
    std::array<float, 3> middle{};
    for (const std::int32_t v : f.corners) {
        const float* const at = &p.positions[static_cast<std::size_t>(v) * 3];
        loop.push_back(vec4({at[0], at[1], at[2]}));
        for (std::size_t i = 0; i < 3; ++i) middle[i] += at[i];
    }
    for (float& m : middle) m /= static_cast<float>(f.corners.size());
    const WindingReport::Face* const w = p.winding.find(f.id);
    Fields row;
    row.add("faceId", f.id).add("part", p.name).add("loop", std::move(loop));
    if (w) row.add("normal", round3(w->normal));
    row.add("centroid", vec4(middle)).add("area", w ? round4(w->area) : Value(0.0)).add("planar", !w || !w->bent);
    row.add("orientation", w ? orientation_name(w->orientation) : "unknown").add("orientationMethod", w ? method_name(w->method) : "none");
    const auto mapping = d.mappings.find(f.id);
    if (mapping == d.mappings.end()) return row;
    const om::FaceMapping& m = mapping->second;
    row.add("materialId", m.material_id);
    const auto material = std::ranges::find(d.materials(), m.material_id, &om::Material::material_id);
    if (material != d.materials().end()) row.maybe("materialName", material->name);
    return row.add("uvRegion", exact(std::array{m.u0, m.v0, m.u1, m.v1})).add("uvRotation", m.uv_rotation_degrees);
}

std::vector<const AssetDigest::Part*> parts_of(const AssetScope& s, const AssetDigest& d, const Value& args) {
    if (const auto part = text_of(args, "part")) return {&d.part(*part, s.name_of("mesh_summary"))};
    std::vector<const AssetDigest::Part*> out;
    for (const AssetDigest::Part& p : d.parts) out.push_back(&p);
    return out;
}

Reply face_data(const AssetScope& s, const Value& args) {
    constexpr int kUsual = 32, kMost = 128;
    const DigestPtr d = digest_of(s, args);
    need_mesh(s, *d);
    const auto wanted = ints_of(args, "face_ids").value_or(std::vector<int>());
    const int offset = int_or(args, "offset", 0), limit = int_or(args, "limit", 0), page = limit <= 0 ? kUsual : std::min(limit, kMost);
    Array rows;
    int total = 0;
    for (const AssetDigest::Part* p : parts_of(s, *d, args)) {
        for (const AssetDigest::Face& f : p->faces) {
            if (!wanted.empty() && !std::ranges::contains(wanted, f.id)) continue;
            if (++total > offset && static_cast<int>(rows.size()) < page) rows.push_back(face_row(*d, *p, f));
        }
    }
    const bool more = offset + static_cast<int>(rows.size()) < total;
    return about(*d).add("faces", std::move(rows)).add("total", total).add("truncated", more);
}

// ---- The pictures

paint::Box part_of_picture(const AssetScope& s, const Value& args, const RgbaImage& picture) {
    const auto r = ints_of(args, "rect");
    if (!r) return {0, 0, picture.width, picture.height};
    if (r->size() != 4) throw Refusal("rect must be [x,y,w,h]");
    const paint::Box b{(*r)[0], (*r)[1], (*r)[2], (*r)[3]};
    if (b.x < 0 || b.y < 0 || b.w <= 0 || b.h <= 0 || b.w > picture.width - b.x || b.h > picture.height - b.y) {
        throw out_of_range("rect", b.x, 0, picture.width - 1, "texture " + size_text(picture.width, picture.height), s.name_of("mesh_summary"));
    }
    return b;
}

// Java's tool reads each colour backwards, alpha for red and so on, and says so in the legend. Kept until somebody decides otherwise (OpenMason #9): without
// this the colours are right.
paint::Pixels backwards(const paint::Pixels& pixels) {
    paint::Pixels out = pixels;
    std::vector<paint::Color> all = pixels.all();
    for (paint::Color& c : all) c = paint::pack(paint::alpha(c), paint::blue(c), paint::green(c), paint::red(c));
    out.replace(std::move(all));
    return out;
}

Reply texture_describe(const AssetScope& s, const Value& args) {
    constexpr int kLongest = 64;  // of a grid
    const DigestPtr d = digest_of(s, args);
    const auto material = int_of(args, "material");
    const PixelTextOptions options = PixelTextOptions::of(args);
    const RgbaImage picture = d->picture(material, s.name_of("mesh_summary"));
    const paint::Box box = part_of_picture(s, args, picture);
    const paint::Pixels pixels = backwards(paint::pixels_of(picture));
    Fields out = about(*d);
    out.add("texture", material ? "material:" + std::to_string(*material) : "default").add("textureSize", size_text(picture.width, picture.height));
    const int longest = std::max(box.w, box.h);
    if (longest <= kLongest) return out.add("describe", describe_pixels(pixels, box, options));
    const int step = (longest + kLongest - 1) / kLongest;
    paint::Pixels fewer(std::max(1, box.w / step), std::max(1, box.h / step));
    for (int y = 0; y < fewer.height(); ++y) {
        for (int x = 0; x < fewer.width(); ++x) fewer.put(x, y, pixels.at(box.x + x * step, box.y + y * step));
    }
    out.add("downsampled", size_text(box.w, box.h) + " -> " + size_text(fewer.width(), fewer.height()) + " (pass rect for exact pixels)");
    return out.add("describe", describe_pixels(fewer, {0, 0, fewer.width(), fewer.height()}, options));
}

// Every pixel this many times, as often as it fits.
RgbaImage enlarged(const RgbaImage& image, int longest) {
    const int times = std::max(1, longest / std::max(image.width, image.height));
    RgbaImage out{image.width * times, image.height * times, {}};
    out.pixels.reserve(image.pixels.size() * static_cast<std::size_t>(times) * static_cast<std::size_t>(times));
    for (int y = 0; y < out.height; ++y) {
        for (int x = 0; x < out.width; ++x) {
            const auto at = (static_cast<std::ptrdiff_t>(y / times) * image.width + x / times) * 4;
            out.pixels.insert(out.pixels.end(), image.pixels.begin() + at, image.pixels.begin() + at + 4);
        }
    }
    return out;
}

Reply texture_export(const AssetScope& s, const Value& args) {
    constexpr int kLargest = 512, kEnlarged = 256;
    const DigestPtr d = digest_of(s, args);
    const auto material = int_of(args, "material");
    const RgbaImage picture = d->picture(material, s.name_of("mesh_summary"));
    std::string name = text_of(args, "out").value_or("");
    if (name.empty()) {
        name = material ? "material_" + std::to_string(*material) : "default";
        for (const std::string& look : {d->state, d->variant}) name += look.empty() ? "" : "_" + look;
    }
    name = clean_file_name(name, "texture");
    if (!lower(name).ends_with(".png")) name += ".png";
    const auto exports = s.files.sandbox().path(WriteRoot::exports);
    if (!exports) throw Refusal("root_unavailable: there is no folder for exports");
    // Always there, and only an agent's own: nobody is asked.
    const WriteOutcome written = s.files.save_in_place(*exports / from_utf8(clean_file_name(d->asset.id, "asset")) / from_utf8(name), [&](const fs::path& file) {
        std::string error;
        if (!write_file(file, paint::write_png(paint::pixels_of(picture)), &error)) throw std::runtime_error(error);
        return true;
    });
    if (!written.ok) throw Refusal(written.message);
    if (!flag_or(args, "inline", false)) return Object{{"ok", true}, {"file", written.path}, {"size", size_text(picture.width, picture.height)}};
    const int most = int_or(args, "max_size", 0), longest = most > 0 ? std::min(most, kLargest) : kLargest;
    return picture_of(std::max(picture.width, picture.height) > longest ? shrunk(picture, longest) : enlarged(picture, std::min(longest, kEnlarged)));
}

// ---- check_winding, open

Reply check_winding(const AssetScope& s, const Value& args) {
    const DigestPtr d = digest_of(s, args);
    need_mesh(s, *d);
    std::vector<WindingReport> reports;
    for (const AssetDigest::Part* p : parts_of(s, *d, args)) reports.push_back(p->winding);
    Fields out = about(*d);
    Value report = winding_json(reports);
    for (auto& [key, v] : *report.object()) out.add(key, std::move(v));
    return out;
}

// A copy, beside the models that are open: nothing is lost by it, so nobody is asked.
Reply open(const AssetScope& s, const Value& args) {
    const AssetModel m = model_of(s, args);
    if (!s.models) return Object{{"opened", false}, {"reason", "approval_unavailable"}, {"message", "the Open Mason UI is not running"}};
    return s.main.run([&]() -> Reply {
        std::string error;
        if (s.models->create(m.asset.name, *m.omo, &error)) return Object{{"opened", true}, {"message", "opened copy of " + m.asset.id}};
        return Object{{"opened", false}, {"message", "model failed to load — " + error}, {"reason", "load_failed"}};
    });
}

using Lens = Reply (*)(const AssetScope&, const Value&);
Handler lens(AssetScope s, Lens what) {
    return [s = std::move(s), what](const Value& args) { return what(s, args); };
}

}  // namespace

Handler asset_list_tool(AssetScope s) { return lens(std::move(s), list); }
Handler asset_manifest_tool(AssetScope s) { return lens(std::move(s), manifest); }
Handler asset_mesh_summary_tool(AssetScope s) { return lens(std::move(s), mesh_summary); }
Handler asset_face_data_tool(AssetScope s) { return lens(std::move(s), face_data); }
Handler asset_texture_describe_tool(AssetScope s) { return lens(std::move(s), texture_describe); }
Handler asset_texture_export_tool(AssetScope s) { return lens(std::move(s), texture_export); }
Handler asset_check_winding_tool(AssetScope s) { return lens(std::move(s), check_winding); }
Handler asset_open_tool(AssetScope s) { return lens(std::move(s), open); }

}  // namespace mason::editor::agent
