// Meshes made of the pictures of objects that are only a texture, written into their files. The Java plugin's ItemMeshService and ItemMeshConverter.
#include "agent/asset_catalog.hpp"
#include "agent/asset_fields.hpp"
#include "asset/container.hpp"
#include "asset/container_layout.hpp"
#include "asset/manifest_values.hpp"
#include "asset/sprite_meshes.hpp"

#include <algorithm>

namespace mason::editor::agent {

using asset::AssetState;
using asset::Blob;

namespace {

struct Plan {
    GameAsset asset;
    AssetState state;  // with the new meshes
    bool unchanged = true;
    Array sprites;
};

// The file with its manifest as it is, older layouts too: only its meshes are to change.
AssetState read_as_is(const AssetScope& s, const GameAsset& a) {
    const AssetContainer& c = *a.container;
    const std::string file = bytes_of(s, a);
    AssetState out = asset::read_container(c, std::as_bytes(std::span(file)), a.shown());
    Value read = parse_json(*out.manifest_text).value_or(Value());
    // A field that is described, but not in this file, gets what the sections make of it.
    asset::Forms& forms = *s.desk.forms();
    AssetState now = out;
    forms.load(c, now);
    forms.write(c, now);
    for (const auto& [key, field] : c.fields) {
        if (field.object() && !asset::given(read, key) && asset::given(now.manifest, key)) read.set(key, now.manifest[key]);
    }
    out.manifest = std::move(read);
    return out;
}

Plan plan_of(const AssetScope& s, const GameAsset& a, const asset::SpriteLayout& how) {
    const AssetContainer& c = *a.container;
    Plan out{a, read_as_is(s, a), true, {}};
    AssetState& state = out.state;
    if (!s.type.empty() && a.type != s.type) throw Refusal(a.id + " is a " + a.type + ", not an " + s.type);
    if (state.model) throw Refusal(a.id + " is model-bearing; only sprite " + (s.type.empty() ? "object" : s.type) + "s get a mesh");
    const auto renew = [&](Blob& mesh, const Blob& omt, const std::string& name, const std::string& of) {
        Blob made;
        if (omt && !omt->empty()) {
            const cenda::omformat::RgbaImage picture = asset::sprite_picture(*omt);
            asset::SpriteMesh m = asset::sprite_mesh(picture, name, how);
            if (!m.omo.empty()) {
                Fields row;
                row.unless_empty("state", of).add("size", std::to_string(picture.width) + "x" + std::to_string(picture.height)).add("opaque_pixels", m.opaque);
                out.sprites.push_back(row.add("quads", m.quads).add("triangles", m.triangles).add("omo_bytes", static_cast<std::int64_t>(m.omo.size())));
                made = asset::blob(std::move(m.omo));
            }
        }
        out.unchanged &= made && mesh ? asset::same_mesh(*made, *mesh) : !made && !mesh;
        mesh = std::move(made);
    };
    const std::string name = asset::trimmed(state.name);
    if (state.states.empty()) return renew(state.mesh, state.content.bytes, name, ""), out;
    // Its own first, which is the default state's.
    const auto usual = static_cast<std::size_t>(state.default_state);
    renew(state.states[usual].mesh, state.main(c), name, state.states[usual].name);
    for (std::size_t i = 0; i < state.states.size(); ++i) {
        asset::State& of = state.states[i];
        if (i != usual) renew(of.mesh, of.content.bytes, name + " (" + of.name + ")", of.name);
    }
    return out;
}

Value trouble(const std::string& id, const std::string& status, const std::string& why) { return Object{{"id", id}, {"status", status}, {"message", why}}; }

std::vector<GameAsset> wanted(const AssetScope& s, const std::vector<std::string>& names, Array& errors) {
    const AssetContainer& c = s.container();
    std::vector<GameAsset> out;
    if (names.empty()) {
        const AssetCatalog all(s.desk, s.containers, true);
        for (const GameAsset& a : all.all()) {
            if (s.type.empty() || a.type == s.type) out.push_back(a);
        }
        return out;
    }
    const AssetCatalog catalog(s.desk, s.containers);
    for (const std::string& name : names) {
        if (const GameAsset* const a = catalog.find(name)) out.push_back(*a);
        else errors.push_back(trouble(name, "not_found", "no " + c.name + " named '" + name + "' (see " + s.name_of("list") + " kind=" + c.id + (s.type.empty() ? "" : " type=" + s.type) + ")"));
    }
    return out;
}

// "SBO 1.13", where the manifest says a version.
std::string format_of(const AssetContainer& c) {
    const auto at = std::ranges::find(c.fields, "version", &std::pair<std::string, Value>::first);
    return c.name + (at == c.fields.end() ? "" : " " + at->second.as_string());
}

Reply run(const AssetScope& s, const Value& args) {
    const AssetContainer& c = s.container();
    const bool dry = flag_or(args, "dry_run", false);
    asset::SpriteLayout how;
    how.merged = flag_or(args, "merge", how.merged);
    how.visible = int_or(args, "alpha_threshold", how.visible);
    how.depth = static_cast<float>(number_of(args, "depth").value_or(static_cast<double>(how.depth)));
    const std::vector<std::string> names = texts_of(args, "items");

    Array errors, rows;
    std::vector<Plan> plans;
    const std::vector<GameAsset> assets = s.main.run([&] { return wanted(s, names, errors); });
    for (const GameAsset& a : assets) {  // one at a time: the editor goes on meanwhile
        try {
            if (!dry) {
                if (a.file.empty()) throw Refusal("it is in the plugin's own copy of the game, which is read only");
                (void)s.files.sandbox().check(s.write_kind(c), a.file);
            }
            Plan p = s.main.run([&] { return plan_of(s, a, how); });
            rows.push_back(Object{{"id", a.id}, {"file", a.shown()}, {"unchanged", p.unchanged}, {"sprites", std::move(p.sprites)}});
            if (!p.unchanged) plans.push_back(std::move(p));
        } catch (const std::exception& e) {
            errors.push_back(trouble(a.id, "skipped", e.what()));
        }
    }
    const int count = static_cast<int>(plans.size());
    const auto answer = [&](int written, std::optional<Value> declined = {}) -> Reply {
        Fields out;
        out.add("dry_run", dry).add("items", std::move(rows)).add("errors", std::move(errors)).add("to_write", count).add("written", written);
        return out.maybe("declined", declined);
    };
    if (dry || plans.empty()) return answer(0);

    const std::string what = std::to_string(count) + " " + (s.type.empty() ? "" : s.type + " ") + c.name + "(s)";
    Approval ask{s.name_of("item_mesh", c), "An agent asks to write generated meshes into " + what,
                 {what + " get a generated 3D mesh (" + c.mesh + ", " + format_of(c) + "); textures, states, clips, sounds and game data are kept as they are:"}};
    for (const Plan& p : plans) ask.details.push_back("  " + p.asset.shown());
    if (auto no = confirm(s.files.approvals(), std::move(ask), int_or(args, "timeout_seconds", 60))) return answer(0, std::move(no));
    int written = 0;
    for (const Plan& p : plans) {
        const WriteOutcome out = s.files.save_in_place(p.asset.file, [&](const fs::path& file) {
            std::string error;
            if (!write_file(file, asset::write_container(c, p.state), &error)) throw std::runtime_error(error);
            return true;
        });
        if (out.ok) ++written;
        else errors.push_back(trouble(p.asset.id, "write_failed", out.message));
    }
    s.main.run([&] { s.desk.files_changed(); });
    return answer(written);
}

}  // namespace

Handler asset_item_mesh_tool(AssetScope s) {
    return [s = std::move(s)](const Value& args) { return run(s, args); };
}

}  // namespace mason::editor::agent
