// A new asset of the game, made of the model or the texture that is open: what the "Export" windows do (asset/asset_export.hpp), from the fields an agent
// gives. What the game keeps in it is the plugin's word (mason.agent "export"). The Java plugin's AssetExportService and AssetExportBuilder.
#include "agent/asset_fields.hpp"
#include "agent/model_desk.hpp"
#include "agent/texture_desk.hpp"
#include "asset/asset_export.hpp"
#include "asset/container.hpp"
#include "asset/container_layout.hpp"
#include "asset/form_values.hpp"
#include "asset/manifest_values.hpp"
#include "core/log.hpp"

#include <algorithm>
#include <cstdlib>

namespace mason::editor::agent {

using asset::AssetExport;

namespace {

// ---- What it is made of

struct Source {
    fs::path file;
    std::string name;
    std::optional<Value> failure;  // it had to be saved first, and was not
};

// "model" or "texture"; an .omt means the latter.
bool of_texture(const AssetContainer& c, const Value& params) {
    if (c.model.empty()) return true;
    if (c.texture.empty()) return false;
    const std::string source = field_text(params, "source", ""), word = lower(source);
    const bool omt = asset::given(params, "omt") != nullptr;
    if (source.empty()) return omt;
    if (word == "texture" || word == "omt") return true;
    if (word != "model" && word != "omo") throw Refusal("invalid_params: source must be \"model\" or \"texture\", got \"" + source + "\"");
    if (omt) throw Refusal("invalid_params: omt is only valid with source \"texture\"");
    return false;
}

// The document in its file, saved first when it has to be. what: "model", "texture". name: what it is called itself, whatever its file is.
Source saved(const AssetScope& s, const std::shared_ptr<Document>& d, const std::string& what, const std::string& name, const std::string& ending, const std::function<void()>& on_saved) {
    const auto [file, unsaved] = s.main.run([&] { return std::pair(d->path(), d->unsaved()); });
    if (!file.empty() && !unsaved) return {file, name, {}};
    const auto write = [&](const fs::path& to) {
        std::string error;
        if (d->save_as(to, &error) != SaveResult::saved) throw std::runtime_error(error);
        if (on_saved) on_saved();
        return true;
    };
    WriteOutcome out;
    if (!file.empty()) {
        out = s.files.save_in_place(file, write);
    } else {
        const std::string kind = what == "model" ? "omo" : "omt";
        WriteRequest r{.kind = core_write_kind(kind), .name = what == "model" ? name : what};
        if (what == "model") r.details.push_back("Model: " + name);
        r.details.push_back("Needed before the " + ending + " export — the exporter reads the ." + kind + " from disk.");
        r.saves_model_first = what == "model";
        out = s.files.save(r, write);
    }
    if (out.ok) return {from_utf8(out.path), what == "model" ? name : to_utf8(from_utf8(out.path).filename()), {}};
    const std::string why = out.reason.empty() ? out.status : out.reason, message = out.message;
    out.reason = what + "_save_" + why;
    out.message = "the " + what + " must be saved as " + (what == "model" ? ".omo" : ".omt") + " first: " + message;
    return {{}, name, outcome(out, "exported")};
}

Source source_of(const AssetScope& s, const Value& params, bool texture) {
    const std::string ending = s.extension(s.container());
    if (!texture) {
        const auto model = s.main.run([&] {
            if (!s.models) throw Refusal("Model editor unavailable — is the UI running?");
            if (!s.models->model()) throw Refusal("no_model: nothing is loaded in the model editor");
            return need_model(s.models);
        });
        return saved(s, model, "model", s.main.run([&] { return model->file().name; }), ending, [&] { s.models->saved(*model); });
    }
    if (const Value* const omt = asset::given(params, "omt")) {
        const fs::path file = s.files.sandbox().existing(asset::text_of(*omt));
        if (lower(to_utf8(file.extension())) != ".omt") throw Refusal("invalid_params: omt must be a .omt file, got " + to_utf8(file.filename()));
        return {file, to_utf8(file.filename()), {}};
    }
    const auto open = s.main.run([&] {
        if (!s.textures) throw Refusal("Texture editor unavailable — is the UI running?");
        auto t = need_texture_to_edit(s.textures, std::nullopt);
        if (t->face()) {
            throw Refusal("face_region_active: the active texture tab is a model face, not a standalone texture — pass params.omt, or make a .omt tab active "
                          "(tex_load_project focuses an open one) first");
        }
        return t;
    });
    return saved(s, open, "texture", s.main.run([&] { return to_utf8(open->path().filename()); }), ending, [&] { s.textures->saved(open); });
}

// ---- What it says

std::string without_ending(const std::string& name) {
    if (asset::trimmed(name).empty()) return "Object";
    const std::string file = to_utf8(from_utf8(name).filename());
    const std::size_t dot = file.rfind('.');
    return dot == std::string::npos || dot == 0 ? file : file.substr(0, dot);
}

// "Oak Door!" -> "oak_door"
std::string id_of(const std::string& name) {
    std::string out;
    for (const char ch : lower(name)) {
        const bool counts = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
        if (counts) out += ch;
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    if (out.ends_with('_')) out.pop_back();
    return out;
}

std::string user_name() {
#ifdef _WIN32
    const char* const name = std::getenv("USERNAME");
#else
    const char* const name = std::getenv("USER");
#endif
    return name && *name ? name : "Open Mason";
}

asset::Loop loop_of(const std::string& word) {
    const std::string w = lower(word);
    if (w == "loop" || w == "looping") return asset::Loop::loop;
    return w == "once" || w == "one_shot" || w == "oneshot" ? asset::Loop::once : asset::Loop::clip;
}

void take_texts(const AssetScope& s, const Value& params, AssetExport& e, const std::string& source_name) {
    const AssetContainer& c = *e.container;
    const auto field = [&](std::string_view word, const std::string& usual) { return field_text(params, asset::key_of(c.fields, word), usual); };
    e.form.name = field("$name", without_ending(source_name));
    e.form.id = field("$id", s.main.run([&] { return asset::qualified(s.desk.targets().active(), id_of(e.form.name)); }));
    e.form.pack = field("$pack", "default");
    e.form.author = field("$author", user_name());
    e.form.description = field("$description", "");
    if (c.types.empty()) return;
    const std::string type = field("$type", e.model || c.texture_type.empty() ? c.types.front().id : c.texture_type);
    e.form.type = type_named(c, type);
    const auto of = std::ranges::find(c.types, e.form.type, &AssetContainer::Type::id);
    if (e.model || !of->needs_model) return;
    std::string others;
    for (const AssetContainer::Type& t : c.types) others += t.needs_model ? "" : (others.empty() ? "" : "|") + t.id;
    throw Refusal("invalid_params: " + asset::key_of(c.fields, "$type") + " " + of->id + " needs a model — a texture-only " + c.name + " can be " + others);
}

// The states and variants, each with its files. Returns the name of the default state.
std::string take_rows(const AssetScope& s, const Value& params, AssetExport& e) {
    const AssetContainer& c = *e.container;
    const auto file = [&](const Value& row, std::string_view key) {
        const Value* const v = asset::given(row, key);
        return v ? to_utf8(s.files.sandbox().existing(asset::text_of(*v))) : std::string();
    };
    const auto rows_in = [&](std::string_view word) {
        const Value& v = params[asset::key_of(c.fields, word)];
        return v.array() ? *v.array() : Array{};
    };
    const bool own = c.states.own();
    const std::string content = !own ? "model" : e.model ? "omo" : "omt";
    for (const Value& v : c.states.there() ? rows_in("$states") : Array{}) {
        AssetExport::Row row{field_text(v, "name", ""), "", "", loop_of(field_text(v, "loop", ""))};
        if (!e.model && asset::given(v, "omo")) throw Refusal("invalid_params: state '" + row.name + "' — texture-only states take omt, not omo");
        if (!e.model && asset::given(v, "clip")) throw Refusal("invalid_params: state '" + row.name + "' — texture-only " + c.name + "s cannot carry animation clips");
        row.file = file(v, content);
        if (own && row.file.empty()) row.file = e.source;
        row.clip = file(v, "clip");
        e.states.push_back(std::move(row));
    }
    for (const Value& v : c.variants.there() ? rows_in("$variants") : Array{}) e.variants.push_back({field_text(v, "name", ""), file(v, "model"), "", asset::Loop::clip});
    if (!own || e.states.empty()) return "";
    e.with_states = true;
    const std::string usual = field_text(params, asset::key_of(c.fields, "$defaultState"), e.states.front().name);
    const auto at = std::ranges::find(e.states, usual, &AssetExport::Row::name);
    e.default_state = at == e.states.end() ? 0 : static_cast<int>(at - e.states.begin());
    return usual;
}

// The game's part: from the plugin's script, or without one from the sections a schema describes.
void take_game_data(asset::Forms& forms, const Value& params, AssetExport& e) {
    const AssetContainer& c = *e.container;
    if (forms.tells(c.id, "export")) {
        asset::AssetState about = e.form;
        for (const AssetExport::Row& r : e.states) about.states.push_back({r.name, {}, {}, r.loop, true, {}});
        std::vector<Value> told = forms.tell(c, "export", {params}, about, true);
        if (!told.empty() && told.front().object()) e.form.manifest = std::move(told.front());
        return;
    }
    forms.load(c, e.form, true);
    for (const AssetSection* const section : forms.sections(c.id, false)) {
        const auto [above, name] = asset::parted(section->pointers.back());
        const Value* const v = section->form.empty() ? asset::given(params, name) : nullptr;
        if (!v) continue;
        if (const auto wrong = section->schema.check(*v); !wrong.empty()) throw Refusal("invalid_params: " + name + wrong.front());
        asset::object_at(e.form.manifest, above, true)->set(name, *v);
        e.form.forms.erase(section->id);
    }
}

// ---- Checks

void check(const AssetScope& s, const AssetExport& e, const std::string& default_state) {
    asset::Forms& forms = *s.desk.forms();
    if (const auto p = e.problem(forms)) {
        if (std::string clip = e.clips_problem(); clip == p->text) throw Refusal("clip_incompatible: " + lower(clip.substr(0, 1)) + clip.substr(1));
        throw Refusal("invalid_params: " + p->text);
    }
    if (e.with_states && std::ranges::find(e.states, default_state, &AssetExport::Row::name) == e.states.end()) {
        throw Refusal("invalid_params: Default state '" + default_state + "' is not in the state list");
    }
    asset::ObjectIndex& objects = s.desk.objects();
    if (const auto taken = e.conflict(forms, objects)) {
        const NumericIds& numbers = *objects.numbers_of(e.container->id, e.form.type);
        throw Refusal("numeric_id_conflict: " + std::to_string(taken->number) + " is taken by " + taken->object + " — pass " + number_field(numbers) +
                      " (next free: " + std::to_string(objects.next_free(numbers)) + ")");
    }
}

// Where the game keeps objects of this type is offered.
WriteRequest request(const AssetScope& s, const AssetExport& e, const Value& args) {
    const AssetContainer& c = *e.container;
    WriteRequest r{.kind = s.write_kind(c), .path = text_of(args, "file_path"), .prompt = flag_or(args, "prompt", false), .overwrite = flag_or(args, "overwrite", false)};
    const GameTarget* const game = s.desk.targets().active();
    const std::string subtype = e.subtype(*s.desk.forms());
    r.name = asset::file_name_for(game, e.form.name, c);
    r.details = {c.noun + ": " + e.form.id + (subtype.empty() ? "" : " (" + subtype + ")"),
                 (e.model ? "Model: " : "Texture: ") + to_utf8(from_utf8(e.source).filename())};
    const fs::path tree = game ? s.desk.targets().place(*game).tree : fs::path();
    if (tree.empty() || !game->writable) return r;
    const auto own = game->folders.find(lower(c.id) + "." + lower(subtype));
    const auto all = game->folders.find(lower(c.id));
    std::error_code ec;
    r.root = WriteRoot::target;
    if (own != game->folders.end() && fs::is_directory(tree / from_utf8(own->second), ec)) r.folder = own->second;
    else if (all != game->folders.end()) r.folder = all->second;
    return r;
}

Reply run(const AssetScope& s, const Value& args) {
    const AssetContainer& c = s.container();
    const Value& params = args["params"].is_null() ? args : args["params"];
    AssetExport e;
    e.container = &c;
    e.model = e.form.model = !of_texture(c, params);
    Source source = source_of(s, params, !e.model);
    if (source.failure) return *std::move(source.failure);
    e.source = to_utf8(source.file);
    take_texts(s, params, e, source.name);
    const std::string default_state = take_rows(s, params, e);
    e.form.sounds = new_sounds(s.files, params[asset::key_of(c.fields, "$sounds")]);
    const WriteRequest r = s.main.run([&] {
        if (!s.desk.forms()) throw Refusal("the asset editors are not there: the plugins' scripts do not run — see the Open Mason log");
        take_game_data(*s.desk.forms(), params, e);
        check(s, e, default_state);
        return request(s, e, args);
    });
    const WriteOutcome out = s.files.save(r, [&](const fs::path& file) {
        std::string error;
        if (!write_file(file, e.bytes(*s.desk.forms()), &error)) throw std::runtime_error(error);
        s.desk.files_changed();
        return true;
    });
    Fields answer = outcome(out, "exported");
    answer.add("objectId", e.form.id);
    if (!out.ok) return answer;
    s.main.run([&] {
        const auto open = s.desk.document(c.id);
        std::string error;
        if (open && open->unsaved()) answer.add("message", "not opened in the " + c.name + " editor: '" + open->title() + "' has unsaved changes there");
        else if (!s.desk.open(from_utf8(out.path), &error)) log_warning("Exported {} but could not open it: {}", out.path, error);
    });
    return answer;
}

}  // namespace

Handler asset_export_tool(AssetScope s) {
    return [s = std::move(s)](const Value& args) { return run(s, args); };
}

}  // namespace mason::editor::agent
