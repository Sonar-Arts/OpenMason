// The asset that is open in its window, read and changed by agents: the fields of its manifest, never the models and pictures in it. The Java plugin
// had a draft for this that nobody saw (AssetExportService, SboDraft, SbeDraft); here it is the window's document, and a change is a step to undo.
#include "agent/asset_catalog.hpp"
#include "agent/asset_fields.hpp"
#include "agent/json_text.hpp"
#include "asset/container.hpp"
#include "asset/container_layout.hpp"
#include "asset/form_values.hpp"
#include "asset/manifest_values.hpp"
#include "core/log.hpp"

#include <algorithm>

namespace mason::editor::agent {

using asset::AssetDocument;
using asset::AssetState;

namespace {

using DocumentPtr = std::shared_ptr<AssetDocument>;

DocumentPtr need_open(const AssetScope& s) {
    const AssetContainer& c = s.container();
    if (DocumentPtr d = s.desk.document(c.id)) return d;
    throw Refusal("nothing is loaded in the " + c.name + " editor — call " + s.name_of("draft_open", c) + " first");
}

// ---- What is open

Value character_of(const AssetContainer& c, const AssetState& s) {
    const asset::CharacterReport r = asset::check_character(s.character.bytes, s.content.bytes);
    const auto texts = [](const std::vector<std::string>& list) { return Array(list.begin(), list.end()); };
    const bool good = r.unreadable.empty();
    Fields out;
    out.add("file", c.character).add("source", s.character.label);
    if (good) out.add("profile", r.profile);
    out.add("roles", r.roles);
    if (good) out.add("metrics", Object{{"height", exact(r.height)}, {"eyeHeight", exact(r.eye_height)}, {"width", exact(r.width)}, {"hipHeight", exact(r.hip_height)}});
    out.add("sockets", texts(r.sockets)).add("errors", texts(r.errors)).add("warnings", texts(r.warnings));
    return out.unless_empty("unreadable", r.unreadable);
}

Value shown_document(const AssetScope& s, const AssetDocument& d) {
    const AssetContainer& c = d.container();
    const Value now = d.manifest();
    std::vector<Value> told = s.desk.forms()->tell(c, "describe", {now, d.state().manifest}, d.state());
    Value document = told.empty() ? now : std::move(told.front());
    if (d.state().character) document.set("character", character_of(c, d.state()));
    return Fields().unless_empty("path", to_utf8(d.path())).add("dirty", d.unsaved()).add("document", std::move(document));
}

// ---- open

// The file that is meant. One of another container is refused, with the tool it is for.
fs::path file_of(const AssetScope& s, const std::string& name) {
    const AssetContainer& c = s.container();
    const std::optional<GameAsset> asset = s.main.run([&]() -> std::optional<GameAsset> {
        std::vector<const AssetContainer*> all;
        for (const AssetContainer* const other : s.desk.known().asset_containers.all()) {
            if (s.names.contains("draft_open " + other->id)) all.push_back(other);
        }
        const AssetCatalog catalog(s.desk, all);
        const GameAsset* const found = catalog.find(name);
        return found ? std::optional(*found) : std::nullopt;
    });
    if (asset && asset->container != &c) {
        throw Refusal("wrong_kind: '" + name + "' is a " + s.extension(*asset->container) + " — use " + s.name_of("draft_open", *asset->container));
    }
    if (asset && asset->file.empty()) throw Refusal("read_only_asset: '" + name + "' is in the plugin's own copy of the game — set the game's folder in Preferences to edit it");
    if (asset) return asset->file;
    const fs::path file = s.files.sandbox().existing(name);
    if (lower(to_utf8(file.extension())) != s.extension(c)) throw Refusal("wrong_kind: " + name + " is not a " + s.extension(c) + " file");
    return file;
}

Reply open(const AssetScope& s, const Value& args) {
    const AssetContainer& c = s.container();
    const fs::path file = file_of(s, need_text(args, "asset"));
    if (s.main.run([&] { return s.desk.document(c.id) && s.desk.document(c.id)->unsaved(); })) {
        Approval a{s.name_of("draft_open", c), "An agent asks to open '" + to_utf8(file.filename()) + "' in the " + c.name + " editor",
                   {"File: " + to_utf8(file), "The editor has unsaved changes that will be discarded."}};
        if (auto no = confirm(s.files.approvals(), std::move(a), int_or(args, "timeout_seconds", 0))) return *no;
    }
    return s.main.run([&]() -> Reply {
        std::string error;
        const DocumentPtr now = s.desk.document(c.id);
        // The one that is open, as it is in its file: it keeps its steps to undo.
        const bool same = now && now->path() == normalized(file) && !now->unsaved() && !now->changed_on_disk();
        if (same) s.desk.show(c.id);
        Fields out;
        if (same || s.desk.open(file, &error)) return out.add("opened", true).add("path", to_utf8(file));
        return out.add("opened", false).add("path", to_utf8(file)).add("reason", "load_failed").add("message", "the file did not parse — see the Open Mason log");
    });
}

Reply get(const AssetScope& s, const Value&) {
    return s.main.run([&]() -> Reply { return shown_document(s, *need_open(s)); });
}

// ---- set

void take_words(const AssetContainer& c, AssetState& s, const Value& patch) {
    for (const auto& [key, field] : c.fields) {
        const std::string_view word = asset::word_of(field).word;
        const Value* const v = word.empty() ? nullptr : patch.find(key);
        if (!v) continue;
        const auto text = [&](std::string& into) { into = field_text(patch, key, into); };
        if (word == "$id") text(s.id);
        else if (word == "$name") text(s.name);
        else if (word == "$pack") text(s.pack);
        else if (word == "$author") text(s.author);
        else if (word == "$description") s.description = asset::text_of(*v);
        else if (word == "$type" && !v->is_null()) s.type = type_named(c, asset::text_of(*v));
        else if (word == "$sounds") s.sounds = patched_sounds(c, s, *v), s.odd_sounds.clear();
        else if (word == "$fx") s.fx = asset::read_fx_bindings(*v), s.odd_fx.clear();
        else if (word == "$defaultState" && !s.states.empty()) {
            const std::string name = field_text(patch, key, s.states[static_cast<std::size_t>(s.default_state)].name);
            const auto at = std::ranges::find(s.states, name, &asset::State::name);
            if (at == s.states.end()) throw Refusal("defaultStateName '" + name + "' is not in " + asset::key_of(c.fields, "$states") + "[]");
            s.default_state = static_cast<int>(at - s.states.begin());
        }
    }
}

// Without a word of the plugin: a section is the value its schema describes, by the name of its field.
void take_sections(const asset::Forms& forms, const AssetContainer& c, AssetState& s, const Value& patch) {
    std::vector<std::string> known;
    for (const auto& [key, field] : c.fields) known.push_back(key);
    for (const AssetSection* const section : forms.sections(c.id, false)) {
        const std::string name = asset::parted(section->pointers.back()).second;
        known.push_back(name);
        const Value* const v = patch.find(name);
        if (!v) continue;
        if (!section->form.empty()) throw Refusal("'" + name + "' is drawn by a script, and its plugin does not say how agents change it");
        if (const auto wrong = v->is_null() ? std::vector<std::string>() : section->schema.check(*v); !wrong.empty()) throw Refusal("invalid_params: " + name + wrong.front());
        s.forms[section->id] = *v;
    }
    for (const auto& [key, v] : *patch.object()) {
        if (!std::ranges::contains(known, key)) throw invalid_choice("field", key, known);
    }
}

AssetState patched(asset::Forms& forms, const AssetDocument& d, Value patch) {
    const AssetContainer& c = d.container();
    AssetState s = d.state();
    if (forms.tells(c.id, "patch")) {
        Object all;
        for (const auto& [section, form] : s.forms) all.emplace_back(section, form);
        std::vector<Value> told = forms.tell(c, "patch", {patch, all}, s);
        if (told.size() < 2 || !told[1].object()) throw std::logic_error("patch gave no forms back");
        patch = std::move(told[0]);
        for (auto& [section, form] : *told[1].object()) s.forms[section] = std::move(form);
    } else {
        take_sections(forms, c, s, patch);
    }
    take_words(c, s, patch);
    return s;
}

Reply set(const AssetScope& s, const Value& args) {
    const AssetContainer& c = s.container();
    Value patch = args["patch"];
    if (!patch.object() || patch.object()->empty()) throw Refusal("patch must be a non-empty object of manifest fields");
    // A file, and no field of the manifest.
    std::optional<asset::Part> character;
    if (const std::string key = asset::key_of(c.fields, "$character"); !key.empty() && patch.find(key)) {
        character.emplace();
        if (const Value& v = patch[key]; !v.is_null()) {
            const fs::path file = s.files.sandbox().existing(asset::text_of(v));
            auto content = read_file(file);
            if (!content) throw Refusal("cannot read " + to_utf8(file));
            *character = {asset::blob(*std::move(content)), to_utf8(from_utf8(asset::text_of(v)).filename())};  // as it was given
        }
        patch.erase(key);
    }
    return s.main.run([&]() -> Reply {
        const DocumentPtr d = need_open(s);
        AssetState changed = patch.object()->empty() ? d->state() : patched(*s.desk.forms(), *d, std::move(patch));
        if (character) changed.character = *character;
        d->edit("Set Fields", "", [&](AssetState& now) { now = std::move(changed); });
        s.desk.show(c.id);
        return shown_document(s, *d);
    });
}

// ---- save

std::string problem_of(const AssetScope& s, AssetDocument& d) {
    if (!d.state().fx.empty()) d.know(std::make_shared<const fx::FxCatalog>(fx::FxCatalog::scan(s.desk.project(), s.desk.known(), s.desk.targets())));
    if (const auto p = d.problem()) return p->text;
    if (std::string why = asset::character_problem(d.state()); !why.empty()) return why;
    const auto taken = d.conflict();
    if (!taken) return "";
    const NumericIds& numbers = *s.desk.objects().numbers_of(d.container().id, d.state().type);
    return "numeric_id_conflict: " + std::to_string(taken->number) + " is taken by " + taken->object + "; change " + number_field(numbers);
}

Reply save(const AssetScope& s, const Value& args) {
    const AssetContainer& c = s.container();
    DocumentPtr d;
    const fs::path now = s.main.run([&] {
        d = need_open(s);
        if (const std::string why = problem_of(s, *d); !why.empty()) throw Refusal("invalid_draft: " + why);
        return d->path();
    });
    const auto given = text_of(args, "file_path");
    WriteRequest r{.kind = s.write_kind(c), .path = given ? given : now.empty() ? std::nullopt : std::optional(to_utf8(now))};
    r.prompt = flag_or(args, "prompt", false), r.overwrite = flag_or(args, "overwrite", false);
    r.name = now.empty() ? r.kind.fallback : to_utf8(now.filename());
    r.details = {"Editor: " + c.name + (now.empty() ? "" : " (" + to_utf8(now.filename()) + ")")};
    const auto write = [&](const fs::path& file) {
        std::string error;
        if (d->save_as(file, &error) != SaveResult::saved) throw std::runtime_error(error);
        s.desk.saved(*d);
        return true;
    };
    WriteOutcome out;
    try {
        out = s.files.save(r, write);
    } catch (const Refusal& e) {
        if (given || now.empty() || !std::string_view(e.what()).starts_with("path_outside_sandbox")) throw;
        // Somebody opened this file from elsewhere: they choose where it goes.
        r.path.reset(), r.prompt = true, r.details.clear();
        out = s.files.save(r, write);
    }
    Fields answer = outcome(out, "saved");
    if (out.ok) answer.add("objectId", s.main.run([&] { return asset::trimmed(d->state().id); }));
    return answer;
}

}  // namespace

Handler asset_draft_open_tool(AssetScope s) {
    return [s = std::move(s)](const Value& args) { return open(s, args); };
}
Handler asset_draft_get_tool(AssetScope s) {
    return [s = std::move(s)](const Value& args) { return get(s, args); };
}
Handler asset_draft_set_tool(AssetScope s) {
    return [s = std::move(s)](const Value& args) { return set(s, args); };
}
Handler asset_draft_save_tool(AssetScope s) {
    return [s = std::move(s)](const Value& args) { return save(s, args); };
}

}  // namespace mason::editor::agent
