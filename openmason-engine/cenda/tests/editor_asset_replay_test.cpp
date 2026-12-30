// The edits of a game's Java asset editors, made again (OpenMason #211): fixtures/editor/assets, recorded from Java, its README.md says how to read it. After each
// step a save has the same entries with the same content, the manifest to the byte, or refuses in the same words; so do the export windows.

#include "asset/asset_export.hpp"
#include "asset/fx_checks.hpp"
#include "editor_asset_game.hpp"

#include <cctype>

using namespace mason::editor;
using namespace mason::editor::asset;
using namespace mason::editor::asset::test;

namespace {

struct Desk : Game {
    ObjectIndex objects{known, targets};
    Forms forms{known, objects};
    std::shared_ptr<const fx::FxCatalog> effects = std::make_shared<fx::FxCatalog>(fx::FxCatalog::presets());

    std::unique_ptr<AssetDocument> open(const std::string& file) {
        auto out = std::make_unique<AssetDocument>(container_of(file), game_file(file), forms, objects);
        out->know(effects);
        return out;
    }
};

std::vector<Value> lines_of(const fs::path& file) {
    std::vector<Value> out;
    const std::string text = content_of(file);
    for (std::size_t from = 0; from < text.size();) {
        const std::size_t end = std::min(text.find('\n', from), text.size());
        if (end > from) out.push_back(parse_json(std::string_view(text).substr(from, end - from)).value());
        from = end + 1;
    }
    return out;
}

// An entry of a game file, or a text: {from, entry, label}, {bytes, label}, null.
Part content_of(const Value& v) {
    if (v.is_null()) return {};
    if (const Value* bytes = v.find("bytes")) return {blob(bytes->as_string()), v["label"].as_string()};
    const std::string entry = v["entry"].as_string();
    return {blob(entry_in(test::content_of(game_file(v["from"].as_string())), entry)), v["label"].as_string(entry.substr(entry.rfind('/') + 1))};
}

float number(const Value& v) { return static_cast<float>(v.as_number(0)); }
Loop loop_of(const Value& v) { return v.as_string() == "loop" ? Loop::loop : v.as_string() == "once" ? Loop::once : Loop::clip; }

void set_sound(Sound& s, const Value& step) {
    if (const Value* v = step.find("event")) s.event = v->as_string();
    if (const Value* v = step.find("embedded")) s.embedded = v->as_bool(false);
    if (const Value* v = step.find("resource")) s.resource = v->as_string();
    if (const Value* v = step.find("content")) {
        s.sample = content_of(*v);
        const std::size_t dot = s.sample.label.rfind('.');
        s.extension = dot == std::string::npos ? "wav" : s.sample.label.substr(dot + 1);
    }
    if (const Value* v = step.find("volume")) s.volume = number(*v);
    if (const Value* v = step.find("variation")) s.variation = v->as_bool(true);
    if (const Value* v = step.find("pitchMin")) s.pitch_min = number(*v);
    if (const Value* v = step.find("pitchMax")) s.pitch_max = number(*v);
}

void set_fx(FxBinding& b, const Value& step) {
    if (const Value* v = step.find("event")) b.event = v->as_string();
    if (const Value* v = step.find("fx")) b.fx = v->as_string();
    if (const Value* v = step.find("tint")) b.tint = v->as_bool(false);
    if (const Value* v = step.find("offset")) std::ranges::transform(*v->array(), b.offset.begin(), number);
    if (const Value* v = step.find("params")) {
        b.params.clear();
        for (const Value& p : *v->array()) {
            const Array& values = *p["values"].array();
            FxBinding::Param param{p["name"].as_string(), static_cast<int>(values.size()), {}};
            std::ranges::transform(values, param.values.begin(), number);
            b.params.push_back(std::move(param));
        }
    }
}

constexpr const char* kEntity = "stonebreak.sbe.entity-type";
Value entity_type(const Value& index) {
    constexpr const char* kTypes[] = {"mob", "npc", "projectile", "vehicle", "other"};
    return Object{{"id", kTypes[index.as_integer(0)]}};
}

// What the windows do for one edit.
void make(AssetState& s, const Value& step) {
    const std::string op = step["op"].as_string();
    const auto row = static_cast<std::size_t>(step["row"].as_integer(0));
    const std::string name = step["name"].as_string(), event = step["event"].as_string();
    const auto erase = [&](auto& rows) { rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(row)); };
    if (op == "set") {
        const std::pair<const char*, std::string*> fields[] = {{"id", &s.id}, {"name", &s.name}, {"type", &s.type},
                                                              {"pack", &s.pack}, {"author", &s.author}, {"description", &s.description}};
        for (const auto& [field, text] : fields) {
            if (step["field"].as_string() == field) *text = step["value"].as_string();
        }
    } else if (op == "rendering") {
        s.forms["stonebreak.sbo.rendering"] = Object{{"layer", step["layer"]}, {"transparent", step["transparent"]}};
    } else if (op == "form") {
        s.forms[step["section"].as_string()] = step["section"] == Value(kEntity) ? entity_type(step["form"]["index"]) : step["form"];
    } else if (op == "state.add") {
        s.states.emplace_back().name = name;
        if (s.states.size() == 1) s.default_state = 0;
    } else if (op == "state.name") {
        s.states[row].name = name;
    } else if (op == "state.remove") {
        erase(s.states);
        const int left = static_cast<int>(s.states.size());
        if (s.default_state >= left) s.default_state = std::max(0, left - 1);
        else if (s.default_state > static_cast<int>(row)) --s.default_state;
    } else if (op == "state.default") {
        s.default_state = static_cast<int>(row);
    } else if (op == "state.content") {
        s.states[row].content = content_of(step["content"]);
    } else if (op == "state.clip") {
        State& state = s.states[row];
        state.clip = content_of(step["content"]);
        state.loop = Loop::clip;
        state.clip_loops = !state.clip || clip_info(*state.clip.bytes).loop;
    } else if (op == "state.loop") {
        s.states[row].loop = loop_of(step["loop"]);
    } else if (op == "variant.add") {
        s.variants.emplace_back().name = name;
    } else if (op == "variant.name") {
        s.variants[row].name = name;
    } else if (op == "variant.remove") {
        erase(s.variants);
    } else if (op == "variant.content") {
        s.variants[row].model = content_of(step["content"]);
    } else if (op == "sound.add") {
        s.sounds.emplace_back().event = event;
    } else if (op == "sound.set") {
        set_sound(s.sounds[row], step);
    } else if (op == "sound.remove") {
        erase(s.sounds);
    } else if (op == "fx.add") {
        s.fx.emplace_back();
        set_fx(s.fx.back(), step);
    } else if (op == "fx.set") {
        set_fx(s.fx[row], step);
    } else if (op == "fx.remove") {
        erase(s.fx);
    } else if (op == "character") {
        s.character = content_of(step["content"]);
    } else if (op == "model") {
        s.content = content_of(step["content"]);
    } else {
        throw std::runtime_error("no step " + op);
    }
}

// What Java would write: with the meshes the file came with, by the names of the states, right or not. Java never makes one.
std::string as_java(Forms& forms, const AssetContainer& c, AssetState s, const AssetState& opened) {
    forms.write(c, s);
    s.mesh = opened.mesh;
    for (std::size_t i = 0; i < s.states.size(); ++i) {
        const auto before = std::ranges::find(opened.states, trimmed(s.states[i].name), [](const State& state) { return trimmed(state.name); });
        s.states[i].mesh = before == opened.states.end() ? nullptr : before->mesh;
        if (static_cast<int>(i) == s.default_state && opened.mesh) s.states[i].mesh = opened.mesh;
    }
    return write_container(c, s);
}

// wanted: null or a list of [name, sha256, ..] without the manifest.
void check_entries(const std::string& what, const std::string& zip, const Value& wanted) {
    if (!wanted.array()) return;
    std::string is, was;
    for (const auto& e : cenda::omformat::read_zip(bytes_of(zip))) {
        if (e.name != "manifest.json") is += e.name + " " + sha256(text_of(e.data)) + "\n";
    }
    for (const Value& e : *wanted.array()) {
        if ((*e.array())[0].as_string() != "manifest.json") was += (*e.array())[0].as_string() + " " + (*e.array())[1].as_string() + "\n";
    }
    CHECK_SAME(what, is, was);
}

// full: Java's whole manifest where there is one, to show what is another.
void check_manifest(const std::string& what, const std::string& manifest, const std::string& digest, const fs::path& full = {}) {
    if (sha256(manifest) == digest) return;
    ++failures;
    if (const auto wanted = full.empty() ? std::nullopt : read_file(full)) CHECK_SAME(what, manifest, *wanted);
    else std::fprintf(stderr, "%s: another manifest:\n%s\n", what.c_str(), manifest.substr(0, 1500).c_str());
}

void check_after(Desk& desk, const AssetDocument& doc, const AssetState& opened, const Value& after, const std::string& what, const fs::path& full = {}) {
    const auto problem = doc.problem();
    const std::string text = problem ? problem->text : "";
    CHECK_SAME(what, text, after["problem"].as_string());
    // The window saves it all the same; Java's tools for agents refused, and #9 is to ask this too.
    if (const Value* agents = after.find("problemOnlyForAgents")) CHECK_SAME(what + " (agents)", character_problem(doc.state()), agents->as_string());
    if (after["problem"].string()) CHECK_SAME(what + " (tab)", problem ? problem->tab : "", after["tab"].as_string());
    if (!after["problem"].is_null() || after.find("throws")) return;

    const std::string zip = as_java(desk.forms, doc.container(), doc.state(), opened);
    check_manifest(what, entry_in(zip, "manifest.json"), after["manifest"].as_string(), full);
    check_entries(what, zip, after["entries"]);
    const auto taken = doc.conflict();
    CHECK_SAME(what + " (number)", taken ? "numeric_id_conflict: " + std::to_string(taken->number) + " is taken by " + taken->object + "; change gameProperties.numericId" : "",
               after["conflict"].as_string());
}

// Files of every version of the formats; with "every_file" also all the others.
void resaved(Desk& desk, bool every_file) {
    const Value recorded = parse_json(test::content_of(kRecorded / "resaved.json")).value();
    for (const auto& [name, entries] : *recorded["files"].object()) {
        if (!every_file && !name.starts_with("files/")) continue;
        const auto doc = desk.open(name);
        const std::string read = test::content_of(game_file(name));
        CHECK(doc->bytes() == read && !doc->unsaved());  // as it is, unless somebody edits it
        doc->edit("Description", "d", [&](AssetState& s) { s.description = recorded["description"].as_string(); });
        std::string full = name;
        std::ranges::replace(full, '/', '-');
        const std::string zip = as_java(desk.forms, doc->container(), doc->state(), doc->state());
        check_manifest(name, entry_in(zip, "manifest.json"), (*(*entries.array())[0].array())[1].as_string(), kRecorded / ("manifests/resaved-" + full + ".json"));
        check_entries(name, zip, entries);
        CHECK(doc->unsaved() && doc->history().undo() && doc->bytes() == read && !doc->unsaved());
    }
}

void steps(Desk& desk, const std::string& name) {
    const std::vector<Value> lines = lines_of(kRecorded / "steps" / (name + ".jsonl"));
    const auto doc = desk.open(lines[0]["file"].as_string());
    const AssetState opened = doc->state();
    int at = 0;
    const std::uint64_t first = doc->revision();
    for (std::size_t i = 1; i < lines.size(); ++i) {
        const Value& step = lines[i];
        const std::string op = step["op"].as_string(), what = name + " step " + std::to_string(at) + " " + op;
        if (op == "loaded") continue;  // what a form holds is the business of editor_asset_forms_test.cpp
        doc->edit(op, "", [&](AssetState& s) { make(s, step); });
        check_after(desk, *doc, opened, step["after"], what);
        ++at;
    }
    const std::string last = doc->problem() ? "" : doc->bytes();
    if (const auto full = read_file(kRecorded / "manifests" / ("steps-" + name + ".json")); full && !doc->problem()) {
        CHECK_SAME(name + " at last", entry_in(as_java(desk.forms, doc->container(), doc->state(), opened), "manifest.json"), *full);
    }
    // All of it back, and again.
    const std::string read = test::content_of(doc->path());
    while (doc->history().undo()) CHECK(doc->revision() > first);
    CHECK(doc->bytes() == read && !doc->unsaved());
    while (doc->history().redo()) {}
    if (!last.empty()) CHECK(doc->bytes() == last);
}

void checks(Desk& desk) {
    for (const Value& line : lines_of(kRecorded / "checks.jsonl")) {
        const std::string what = line["what"].as_string();
        const auto doc = desk.open(line["file"].as_string());
        const AssetState opened = doc->state();
        for (const Value& step : *line["steps"].array()) doc->edit(what, what, [&](AssetState& s) { make(s, step); });
        CHECK(doc->history().undo_label() == what);  // all of one key is one step
        const AssetState& s = doc->state();
        // Neighbour shapes know the states as they are now; in Java only those the file was opened with.
        if (!line["what"].as_string().contains("to be mended")) check_after(desk, *doc, opened, line["after"], what);

        std::string is, was;
        const auto rows = [&](const char* kind, std::size_t n, const auto& problem) {
            for (std::size_t i = 0; i < n; ++i) {
                if (const std::string why = problem(i); !why.empty()) is += std::string(kind) + " " + std::to_string(i) + ": " + why + "\n";
            }
        };
        rows("states", s.states.size(), [&](std::size_t i) { return state_problem(doc->container(), s, i); });
        rows("variants", s.variants.size(), [&](std::size_t i) { return variant_problem(s, i); });
        rows("sounds", s.sounds.size(), [&](std::size_t i) { return sound_problem(s, i); });
        rows("fx", s.fx.size(), [&](std::size_t i) { return fx_problem(s, i, desk.effects.get()); });
        for (std::size_t i = 0; i < s.fx.size(); ++i) {
            for (const std::string& warning : fx_warnings(s, i, *desk.effects)) is += warning + "\n";
        }
        for (const char* kind : {"states", "variants", "sounds", "fx"}) {
            const Value& errors = line["rowErrors"][kind];
            if (!errors.object()) continue;
            for (const auto& [row, why] : *errors.object()) was += std::string(kind) + " " + row + ": " + why.as_string() + "\n";
        }
        if (line["warnings"].array()) {
            for (const Value& warning : *line["warnings"].array()) was += warning.as_string() + "\n";
        }
        CHECK_SAME(what + " (rows)", is, was);
    }
}

// The document around it: steps, what a save adds, and a file nobody can write.
void a_document(Desk& desk) {
    const TempFolder folder;
    const fs::path file = folder.path / "SB_Bow.sbo";
    const std::string read = test::content_of(game_file("sbo/items/SB_Bow.sbo"));
    CHECK(write_file(file, read));
    AssetDocument doc(desk.container("sbo"), file, desk.forms, desk.objects);
    doc.edit("Nothing", "", [](AssetState& s) { s.name = std::string(s.name); });
    CHECK(!doc.history().can_undo() && !doc.unsaved() && doc.type() == "sbo");
    const std::string name = doc.state().name;
    for (const char* text : {"B", "Bo", "Bog"}) doc.edit("Name", "name", [&](AssetState& s) { s.name = text; });
    doc.seal();
    doc.edit("Name", "name", [](AssetState& s) { s.name = "Bogen"; });
    CHECK(doc.history().undo() && doc.state().name == "Bog" && doc.history().undo() && doc.state().name == name && !doc.history().can_undo());
    CHECK(doc.history().redo() && doc.manifest()["objectName"] == Value("Bog"));

    // This item is from before there were meshes: a save makes them, for each of its states.
    std::string error;
    CHECK(!names_in(read).back().ends_with("mesh.omo") && doc.save(false, &error) == SaveResult::saved && !doc.unsaved());
    const std::string saved = test::content_of(file);
    CHECK(std::ranges::count_if(names_in(saved), [](const std::string& n) { return n.ends_with("mesh.omo"); }) == 5);
    AssetDocument again(desk.container("sbo"), file, desk.forms, desk.objects);
    CHECK(again.state().states.size() == 5 && again.state().mesh && again.bytes() == saved);

    // Back to how it was opened is the file as it was opened.
    CHECK(doc.history().undo() && doc.unsaved() && doc.bytes() == read);
    doc.edit("Add State", "", [](AssetState& s) { s.states.emplace_back().name = "new"; });
    CHECK(doc.save(false, &error) == SaveResult::failed && error == "State 'new' has no asset bytes." && test::content_of(file) == saved);
}

// ---- The export windows

struct NoUi : FormUi {
    Value call(std::string_view, const std::vector<Value>&) override { return {}; }
};

// Files of these contents, called as they were in Java.
class Files {
public:
    std::string of(const Value& content) {
        if (content.is_null()) return "";
        const Part part = content_of(content);
        std::string name = part.label;
        std::ranges::replace(name, '/', '-');
        const fs::path file = folder_.path / from_utf8(name);
        CHECK(write_file(file, *part.bytes));
        return to_utf8(file);
    }

private:
    TempFolder folder_;
};

std::string at_a_time(const std::string& manifest) {
    Value v = parse_json(manifest).value();
    v.set("createdAt", "2026-01-01T00:00:00Z");
    // Java makes no meshes.
    const auto plain = [](Value& o) { o.erase("meshFile"), o.erase("meshChecksum"); };
    plain(v);
    if (Value* states = v.find("states"); states != nullptr && states->array()) std::ranges::for_each(*states->array(), plain);
    return write_json(v);
}

void take_rows(std::vector<AssetExport::Row>& rows, const Value& wanted, Files& files) {
    if (!wanted.array()) return;
    std::vector<AssetExport::Row> before = rows;
    rows.assign(wanted.array()->size(), {});
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const Value& w = (*wanted.array())[i];
        rows[i].name = w["name"].as_string();
        rows[i].file = w.find("content") ? files.of(w["content"]) : i < before.size() ? before[i].file : "";
        rows[i].clip = files.of(w["clip"]);
        rows[i].loop = loop_of(w["loop"]);
    }
}

void export_one(Desk& desk, const Value& line) {
    const std::string what = line["what"].as_string(), kind = line["kind"].as_string();
    const AssetContainer& c = desk.container(kind);
    const GameTarget* target = desk.targets.active();
    Files files;
    const std::string source = files.of(line["source"]);
    AssetExport e = AssetExport::of(c, !line["texture"].as_bool(kind == "sbt"), source, source, target, desk.forms);
    const std::string number = "stonebreak.sbo-export.game-properties";
    const auto drawn = [&] {
        for (const AssetSection* section : desk.forms.sections(c.id, true)) {
            NoUi ui;
            if (section->id != number) continue;
            if (auto edit = desk.forms.draw(c, *section, e.form, ui, true)) e.form.forms[section->id] = std::move(edit->form);
        }
    };
    const Value &begun = line["opened"], &set = line["set"];
    CHECK_SAME(what + " id", e.form.id, begun["id"].as_string());
    CHECK_SAME(what + " name", e.form.name, begun["name"].as_string());
    CHECK(e.form.pack == begun["pack"].as_string() && e.possible() == begun["canExport"].as_bool(false));
    CHECK(c.types.empty() || e.form.type == c.types[static_cast<std::size_t>(begun["type"].as_integer(0))].id);
    drawn();
    if (begun.find("numericId")) CHECK(e.form.forms[number]["numericId"] == begun["numericId"]);

    if (line["statesOn"].as_bool(false)) {
        e.enable_states(true);
        for (std::size_t i = 0; i < line["seeded"].array()->size(); ++i) CHECK_SAME(what + " seeded", e.states.at(i).name, (*line["seeded"].array())[i].as_string());
    }
    take_rows(e.states, line["states"], files);
    take_rows(e.variants, line["variants"], files);
    e.default_state = static_cast<int>(line["default"].as_integer(0));
    if (const Value* v = set.find("type")) e.form.type = c.types[static_cast<std::size_t>(v->as_integer(0))].id;
    drawn();
    const std::pair<const char*, std::string*> texts[] = {{"id", &e.form.id}, {"name", &e.form.name}, {"pack", &e.form.pack},
                                                         {"author", &e.form.author}, {"description", &e.form.description}};
    for (const auto& [field, text] : texts) {
        if (const Value* v = set.find(field)) *text = v->as_string();
    }
    if (const Value* v = set.find("numericId")) e.form.forms[number].set("numericId", *v);
    if (const Value* v = set.find("entityType")) e.form.forms[kEntity] = entity_type(*v);

    if (line.find("numericId")) CHECK(e.form.forms[number]["numericId"] == line["numericId"]);
    if (line.find("folder")) CHECK_SAME(what + " folder", target->folder(kind, e.subtype(desk.forms)), line["folder"].as_string());
    const auto problem = e.problem(desk.forms);
    CHECK_SAME(what, problem ? problem->text : "", line["problem"].as_string());
    if (problem && !problem->tab.empty()) CHECK_SAME(what + " tab", problem->tab, line["tab"].as_string(problem->tab));
    if (problem) return;
    const auto taken = e.conflict(desk.forms, desk.objects);
    CHECK_SAME(what + " number", taken ? "numeric_id_conflict: " + std::to_string(taken->number) + " is taken by " + taken->object : "", line["conflict"].as_string());
    if (!line.find("entries")) return;
    CHECK_SAME(what + " file", file_name_for(target, e.form.name, c), line["fileName"].as_string());

    const std::string zip = e.bytes(desk.forms);
    const Array& entries = *line["entries"].array();
    std::string full = what;
    std::ranges::replace_if(full, [](char ch) { return !std::isalnum(static_cast<unsigned char>(ch)); }, '-');
    while (full.contains("--")) full.replace(full.find("--"), 2, "-");
    check_manifest(what, at_a_time(entry_in(zip, "manifest.json")), (*entries[0].array())[1].as_string(), kRecorded / ("manifests/export-" + full + ".json"));
    std::string is, was;
    int meshes = 0;
    for (const auto& entry : cenda::omformat::read_zip(bytes_of(zip))) {
        if (entry.name.ends_with("mesh.omo")) ++meshes;
        else if (entry.name != "manifest.json") is += entry.name + " " + sha256(text_of(entry.data)) + "\n";
    }
    for (const Value& entry : std::span(entries).subspan(1)) was += (*entry.array())[0].as_string() + " " + (*entry.array())[1].as_string() + "\n";
    CHECK_SAME(what + " entries", is, was);
    CHECK(meshes == (e.model || c.mesh.empty() ? 0 : e.with_states ? static_cast<int>(e.states.size()) : 1));
}

void exports(Desk& desk) {
    for (const Value& line : lines_of(kRecorded / "exports.jsonl")) export_one(desk, line);
    const Value names = parse_json(test::content_of(kRecorded / "file_names.json")).value();
    for (const Value& v : *names.array()) {
        const std::string name = v["name"].as_string();
        for (const char* kind : {"sbo", "sbe"}) CHECK_SAME("file name", file_name_for(desk.targets.active(), name, desk.container(kind)), v[kind].as_string());
        CHECK_SAME("file name", file_name_for(nullptr, name, desk.container("sbo")), v["withoutTarget"].as_string());
    }
    CHECK(qualified(nullptr, "a") == "custom:a");
}

}  // namespace

// What an entity says it is counts, not the folder it lies in.
void kinds(Desk& desk) {
    for (const auto& [id, type] : {std::pair{"stonebreak:dinghy", "vehicle"}, {"stonebreak:tophat", "other"}, {"stonebreak:cow", "mob"}}) {
        std::string is = "(not there)";
        for (const ObjectIndex::Object& o : desk.objects.all()) {
            if (o.file_type == "sbe" && o.id == id) is = o.type;
        }
        CHECK_SAME(id, is, type);
    }
}

int main(int argc, char** argv) {
    const bool every_file = argc > 1 && std::string_view(argv[1]) == "every_file";
    try {
        Desk desk;
        kinds(desk);
        resaved(desk, every_file);
        if (every_file) return failures == 0 ? 0 : 1;
        for (const char* name : {"campfire", "clay", "cobblestone", "cow", "dinghy", "fishing-rod", "furnace-data", "furnace", "goblin", "kelp", "oak-door",
                                 "stone-pickaxe", "torch"}) {
            steps(desk, name);
        }
        checks(desk);
        a_document(desk);
        exports(desk);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "stopped: %s\n", e.what());
        ++failures;
    }
    if (failures == 0) std::puts("asset replay: ok");
    return failures == 0 ? 0 : 1;
}
