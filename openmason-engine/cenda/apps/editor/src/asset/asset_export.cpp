#include "asset/asset_export.hpp"

#include "asset/container.hpp"
#include "asset/numbers.hpp"
#include "asset/sprite_meshes.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace mason::editor::asset {

namespace {

constexpr const char* kNoNamespace = "custom";  // of a project without a game

std::string without_ending(const std::string& file) {
    const std::string name = file.substr(file.find_last_of("/\\") + 1);  // npos + 1 is 0
    return name.substr(0, name.rfind('.'));
}

// The content of a file, or an error with these words and its path.
Blob content_of(const std::string& path, const std::string& otherwise) {
    auto content = read_file(from_utf8(trimmed(path)));
    if (!content) throw std::runtime_error(otherwise + ": " + trimmed(path));
    return blob(std::move(*content));
}

bool given(const std::string& path) { return !trimmed(path).empty(); }

}  // namespace

AssetExport AssetExport::of(const AssetContainer& c, bool model, const std::string& source, const std::string& source_name, const GameTarget* target, Forms& forms) {
    AssetExport out;
    out.container = &c;
    out.model = out.form.model = model;
    out.source = source;
    out.form.pack = "default";
    if (!c.types.empty()) out.form.type = !model && !c.texture_type.empty() ? c.texture_type : c.types.front().id;
    if (given(source_name)) {
        out.form.name = without_ending(source_name);
        std::string id = lower(out.form.name);
        std::ranges::replace(id, ' ', '_');
        out.form.id = qualified(target, id);
    }
    ++forms.opened;
    forms.load(c, out.form, true);
    return out;
}

void AssetExport::enable_states(bool on) {
    with_states = on;
    default_state = 0;
    states.clear();
    if (!on) return;
    Row first{"default", source, "", Loop::clip};
    if (given(source)) {
        const std::string file = lower(source.substr(source.find_last_of("/\\") + 1)), ending = model ? ".omo" : ".omt";
        const std::string name = file.ends_with(ending) ? file.substr(0, file.size() - ending.size()) : file;
        if (!trimmed(name).empty()) first.name = name;
    }
    states = {std::move(first), Row{}};
}

bool AssetExport::uses_states() const { return container->states.there() && (with_states || !container->states.own()); }

AssetState AssetExport::settled(Forms& forms, bool strict) const {
    AssetState out = form;
    out.model = model;
    out.description = trimmed(form.description);
    if (uses_states()) {
        for (const Row& r : states) out.states.push_back({trimmed(r.name), {}, {}, r.loop, true, {}});
        out.default_state = default_state;
    }
    for (const Row& r : variants) out.variants.push_back({trimmed(r.name), {}});
    const std::vector<const AssetSection*> failed = forms.write(*container, out, true);
    if (strict && !failed.empty()) throw std::runtime_error("section '" + failed.front()->title + "' could not be written (see the log)");
    return out;
}

std::string AssetExport::subtype(Forms& forms) const { return folder_part(*container, settled(forms)); }

std::string AssetExport::states_problem() const {
    std::set<std::string> seen;
    if (!container->states.own()) {
        for (const Row& r : states) {
            const std::string name = trimmed(r.name);
            if (name.empty()) return "State name cannot be blank";
            if (!seen.insert(name).second) return "Duplicate state: '" + name + "'";
        }
        return "";
    }
    // One alone means something when it moves; a choice of looks needs two.
    const bool moves = model && std::ranges::any_of(states, [](const Row& r) { return given(r.clip); });
    if (states.size() < 2 && !(states.size() == 1 && moves)) return "At least 2 states are required when states are enabled (or 1 state with an animation clip)";
    const auto usual = static_cast<std::size_t>(default_state);
    if (usual >= states.size() || !given(states[usual].name)) return "A default state must be selected";
    for (const Row& r : states) {
        const std::string name = trimmed(r.name);
        if (name.empty()) return "State names cannot be blank";
        if (!seen.insert(name).second) return "Duplicate state name: " + name;
        if (!given(r.file)) return "State '" + name + "' has no source file";
    }
    return "";
}

std::string AssetExport::variants_problem() const {
    std::set<std::string> seen;
    for (const Row& r : variants) {
        const std::string name = trimmed(r.name);
        if (name.empty()) return "Variant name cannot be blank";
        if (!seen.insert(name).second) return "Duplicate variant: '" + name + "'";
    }
    return "";
}

std::string AssetExport::clips_problem() const {
    if (!model || states.empty() || !uses_states()) return "";
    const auto parts_of = [](const std::string& path) {
        const auto omo = read_file(from_utf8(trimmed(path)));
        return omo ? part_ids(*omo) : std::vector<std::string>();
    };
    const bool own = container->states.own();
    const std::vector<std::string> usual = own ? std::vector<std::string>() : parts_of(source);
    if (!own && usual.empty()) return "";
    for (const Row& r : states) {
        const auto clip = given(r.clip) ? read_file(from_utf8(trimmed(r.clip))) : std::nullopt;
        if (!clip) continue;
        std::vector<std::string> there = given(r.file) ? parts_of(r.file) : usual;
        if (there.empty() && !own) there = usual;
        if (there.empty()) continue;  // it cannot be told
        if (const std::string missing = missing_parts(clip_info(*clip).parts, there); !missing.empty()) {
            return "State '" + trimmed(r.name) + "' clip references parts missing from its model: " + missing;
        }
    }
    return "";
}

std::optional<Problem> AssetExport::section_problem(Forms& forms) const {
    const AssetContainer& c = *container;
    const AssetState s = settled(forms);
    for (const AssetSection* section : forms.sections(c.id, true)) {
        if (std::string why = forms.check(c, *section, s, true); !why.empty()) return Problem{section->metadata ? Problem::kMetadata : section->id, std::move(why)};
    }
    return std::nullopt;
}

std::optional<Problem> AssetExport::problem(Forms& forms) const {
    if (auto p = section_problem(forms)) return p;
    const AssetContainer& c = *container;
    const AssetState s = settled(forms);
    const std::pair<std::string, const std::string*> wanted[] = {{c.noun + " ID", &s.id}, {c.noun + " Name", &s.name}, {c.noun + " Pack", &s.pack}, {"Author", &s.author}};
    for (const auto& [what, text] : wanted) {
        if (!given(*text)) return Problem{Problem::kMetadata, what + " is required"};
    }
    if (uses_states()) {
        if (std::string why = states_problem(); !why.empty()) return Problem{Problem::kStates, std::move(why)};
    }
    if (std::string why = variants_problem(); !why.empty()) return Problem{Problem::kVariants, std::move(why)};
    if (!given(source) && !(c.states.own() && uses_states())) {
        return Problem{"", (model ? "Model must be saved as .OMO" : "Texture must be saved as .OMT") + std::string(" before exporting to .") + c.name};
    }
    if (std::string why = clips_problem(); !why.empty()) return Problem{Problem::kStates, std::move(why)};
    return std::nullopt;
}

std::optional<ObjectIndex::Taken> AssetExport::conflict(Forms& forms, ObjectIndex& objects) const { return holder_of_number(*container, settled(forms), objects); }

std::string AssetExport::bytes(Forms& forms) const {
    if (const auto p = problem(forms)) throw std::runtime_error(p->text);
    const AssetContainer& c = *container;
    AssetState s = settled(forms, true);
    const bool own = c.states.own() && uses_states();
    if (!own) s.content = {content_of(source, model ? "OMO file does not exist" : "OMT file does not exist"), kOriginal};
    for (std::size_t i = 0; i < s.states.size(); ++i) {
        const Row& r = states[i];
        State& state = s.states[i];
        const std::string whose = "state '" + state.name + "'";
        if (given(r.file)) state.content = {content_of(r.file, own ? "State '" + state.name + "' source file does not exist" : "Model override file missing for " + whose), kOriginal};
        if (!model || !given(r.clip)) continue;
        state.clip = {content_of(r.clip, own ? "State '" + state.name + "' clip file does not exist" : "Animation clip file missing for " + whose), kOriginal};
        state.clip_loops = clip_info(*state.clip.bytes).loop;
    }
    for (std::size_t i = 0; i < s.variants.size(); ++i) {
        if (given(variants[i].file)) s.variants[i].model = {content_of(variants[i].file, "Model override file missing for variant '" + s.variants[i].name + "'"), kOriginal};
    }
    make_meshes(c, s, true);
    return write_container(c, s);
}

std::string qualified(const GameTarget* target, const std::string& name) { return (target != nullptr ? target->name_space : kNoNamespace) + ":" + name; }

std::string file_name_for(const GameTarget* target, const std::string& name, const AssetContainer& c) {
    const std::string usual = c.file_name + "." + c.id;
    if (c.folder_by.empty()) return usual;  // it has no place in a game, and no name for one
    std::string words;
    bool starts = true;
    for (const char ch : trimmed(name)) {
        const auto u = static_cast<unsigned char>(ch);
        const bool lower_case = ch >= 'a' && ch <= 'z', counts = lower_case || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || u >= 0x80;
        if (counts) words += starts && lower_case ? static_cast<char>(ch - 'a' + 'A') : ch;
        else if (!starts) words += '_';
        starts = !counts;
    }
    while (words.ends_with('_')) words.pop_back();
    return words.empty() ? usual : (target != nullptr ? target->file_prefix : "") + words + "." + c.id;
}

}  // namespace mason::editor::asset
