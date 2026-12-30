#include "asset/container_layout.hpp"
#include "asset/manifest_values.hpp"
#include "core/log.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mason::editor::asset {

namespace {

using cenda::omformat::ZipEntry;

[[noreturn]] void refuse(const std::string& why) { throw std::runtime_error(why); }

std::string extension_of(const std::string& file) {
    const std::size_t dot = file.rfind('.');
    return dot == std::string::npos || dot + 1 == file.size() ? "wav" : file.substr(dot + 1);
}

bool blank(const std::optional<std::string>& text) { return !text || trimmed(*text).empty(); }

// What an element has besides these fields; null = nothing.
template <typename Known>
Value besides(const Value& v, const Known& known) {
    Value out;
    if (!v.object()) return out;
    for (const auto& [key, field] : *v.object()) {
        if (!known(key)) out.set(key, field);
    }
    return out;
}
Value besides(const Value& v, std::initializer_list<std::string_view> known) {
    return besides(v, [&](const std::string& key) { return std::ranges::find(known, key) != known.end(); });
}

// A sound as SoundJson reads it. None, with the reason in the log, for one that cannot be.
std::optional<Sound> read_sound(const Value& v) {
    const auto number = [&](std::string_view key, float usual) {
        const Value* there = given(v, key);
        return there != nullptr ? static_cast<float>(number_of(*there)) : usual;
    };
    Sound s;
    s.pitch_min = number("pitchMin", 0.9f);
    s.pitch_max = std::max(number("pitchMax", 1.1f), s.pitch_min);  // one limit alone moves the other
    s.volume = number("volume", 1);
    if (const Value* there = given(v, "variation")) s.variation = flag_of(*there);
    s.event = text_at(v, "event").value_or("");
    const auto file = text_at(v, "file"), resource = text_at(v, "resource");
    s.embedded = !blank(file);
    std::string why;
    if (trimmed(s.event).empty()) why = "sound event cannot be blank";
    else if (s.embedded == !blank(resource)) why = "sound def for event '" + s.event + "' must carry exactly one of an embedded file or a resource path";
    else if (s.embedded && !given(v, "checksum")) why = "embedded sound def for event '" + s.event + "' requires a checksum";
    else if (!(s.volume > 0)) why = "sound volume must be > 0, got " + shown(s.volume);
    else if (!(s.pitch_min > 0)) why = "sound pitch range must satisfy 0 < pitchMin <= pitchMax";
    if (!why.empty()) {
        log_warning("Skipping invalid sound def in manifest: {}", why);
        return std::nullopt;
    }
    s.extra = besides(v, {"event", "file", "checksum", "resource", "volume", "pitchMin", "pitchMax", "variation"});
    if (s.embedded) s.extension = extension_of(*file);
    else s.resource = *resource;
    return s;
}

std::vector<float> numbers_in(const Value& v, const std::string& what) {
    std::vector<float> out;
    if (v.is_number()) return {static_cast<float>(v.as_number(0))};
    if (!v.array() || !std::ranges::all_of(*v.array(), &Value::is_number)) refuse(what);
    for (const Value& e : *v.array()) out.push_back(static_cast<float>(e.as_number(0)));
    if (!std::ranges::all_of(out, [](float f) { return std::isfinite(f); })) refuse(what);
    return out;
}

// An FX binding as FxJson reads it. Throws for one that cannot be.
FxBinding read_fx(const Value& v) {
    if (!v.object()) refuse("an fx binding is a JSON object");
    FxBinding b;
    if (const Value* offset = given(v, "offset")) {
        const std::vector<float> at = numbers_in(*offset, "fx offset must be [x, y, z]");
        if (!offset->array() || at.size() != 3) refuse("fx offset must be [x, y, z]");
        std::ranges::copy(at, b.offset.begin());
    }
    if (const Value* params = given(v, "params")) {
        if (!params->object()) refuse("fx params must be an object");
        for (const auto& [name, value] : *params->object()) {
            const std::vector<float> numbers = numbers_in(value, "fx parameter '" + name + "' must be a number or a number array");
            if (numbers.size() != 1 && numbers.size() != 3 && numbers.size() != 4) refuse("an FX parameter value has 1, 3 or 4 components, got " + std::to_string(numbers.size()));
            if (trimmed(name).empty()) refuse("an fx parameter's name is blank");
            FxBinding::Param p{name, static_cast<int>(numbers.size()), {}};
            std::ranges::copy(numbers, p.values.begin());
            b.params.push_back(std::move(p));
        }
    }
    b.event = text_at(v, "event").value_or("");
    b.fx = text_at(v, "fx").value_or("");
    if (trimmed(b.event).empty()) refuse("fx event cannot be blank");
    if (trimmed(b.fx).empty()) refuse("fx id for event '" + b.event + "' cannot be blank");
    if (const Value* tint = given(v, "tintFromTexture")) b.tint = flag_of(*tint);
    b.extra = besides(v, {"event", "fx", "offset", "params", "tintFromTexture"});
    return b;
}

class Reading {
public:
    Reading(const AssetContainer& c, std::span<const std::byte> file, const std::string& name) : c_(c), name_(name) {
        for (ZipEntry& e : cenda::omformat::read_zip(file)) {
            std::string content(reinterpret_cast<const char*>(e.data.data()), e.data.size());
            entries_.push_back({std::move(e.name), blob(std::move(content))});
        }
        const Entry* manifest = find(c.manifest);
        if (manifest == nullptr) refuse("Missing " + c.manifest + " in " + c.name + " file: " + name);
        std::string error;
        auto fields = parse_json(*manifest->content, &error);
        if (!fields || !fields->object()) refuse("Malformed " + c.manifest + " in " + c.name + " file: " + name + (error.empty() ? "" : " (" + error + ")"));
        out_.manifest = std::move(*fields);
        out_.manifest_text = manifest->content;
    }

    AssetState read() {
        read_texts();
        read_content();
        if (c_.states.there()) read_states();
        if (c_.variants.there()) read_variants();
        read_bindings();
        if (!c_.character.empty()) out_.character = referred(at("$character"), "(embedded)");
        gather();
        for (Entry& e : entries_) {
            // Entries with a name of the container's own are its own, used or not.
            const bool own = e.used || e.name == c_.manifest || e.name == c_.model || e.name == c_.texture || e.name == c_.mesh || e.name == c_.character;
            if (!own) out_.others.push_back({e.name, {}, false}), put(out_.others.back(), *e.content);
        }
        return std::move(out_);
    }

private:
    struct Entry {
        std::string name;
        Blob content;
        bool used = false;
    };

    static void put(ZipEntry& e, const std::string& content) {
        const std::span<const std::byte> bytes = std::as_bytes(std::span(content));
        e.data.assign(bytes.begin(), bytes.end());
    }
    Entry* find(std::string_view name) {
        const auto it = std::ranges::find(entries_, name, &Entry::name);
        return it == entries_.end() ? nullptr : &*it;
    }
    Blob take(std::string_view name) {
        Entry* e = find(name);
        if (e == nullptr) return nullptr;
        e->used = true;
        return e->content;
    }
    const Value& at(std::string_view word) const { return out_.manifest[key_of(c_.fields, word)]; }
    std::optional<std::string> text(std::string_view word) const { return text_at(out_.manifest, key_of(c_.fields, word)); }
    std::string in_file() const { return " in " + c_.name + ": " + name_; }

    void read_texts() {
        for (const std::string_view word : {"$id", "$name", "$type", "$pack", "$checksum", "$author"}) {
            const std::string key = key_of(c_.fields, word);
            if (!key.empty() && !text(word)) refuse("Manifest is missing a required field: " + key + " cannot be null");
        }
        out_.id = text("$id").value_or("");
        out_.name = text("$name").value_or("");
        out_.pack = text("$pack").value_or("");
        out_.author = text("$author").value_or("");
        out_.description = text("$description").value_or("");
        out_.created = text("$created").value_or("");
        if (c_.types.empty()) return;
        const std::string type = lower(text("$type").value_or(""));
        const auto known = std::ranges::find_if(c_.types, [&](const AssetContainer::Type& t) { return lower(t.id) == type; });
        out_.type = known == c_.types.end() ? c_.types.front().id : known->id;
    }

    void read_content() {
        const auto model = text("$model"), texture = text("$texture");
        out_.model = !c_.model.empty();
        if (!c_.model.empty() && !c_.texture.empty()) {
            if (blank(model) == blank(texture)) {
                refuse(c_.name + " must embed exactly one of " + key_of(c_.fields, "$model") + " or " + key_of(c_.fields, "$texture") + " (got omo=" + model.value_or("null") +
                       ", texture=" + texture.value_or("null") + ")");
            }
            out_.model = !blank(model);
        }
        const std::string &named = (out_.model ? model : texture).value_or(""), &usual = out_.model ? c_.model : c_.texture;
        Blob content = take(named);
        if (!content) content = take(usual);
        if (!content && c_.states.own()) refuse("Missing default asset entry" + in_file());
        if (!content) refuse(std::string("Manifest references missing ") + (out_.model ? "OMO" : "OMT") + " entry: " + (named.empty() ? usual : named));
        out_.content = {content, kOriginal};
        if (const auto mesh = text("$mesh"); !c_.mesh.empty() && !blank(mesh)) {
            out_.mesh = take(*mesh);
            if (!out_.mesh) refuse("Manifest declares " + key_of(c_.fields, "$mesh") + " but " + *mesh + " is missing: " + name_);
        }
    }

    // {file, checksum} and what is there; nothing when the file lacks it.
    Part referred(const Value& v, const char* label) {
        if (v.is_null()) return {};
        const auto file = text_at(v, "file");
        if (!file || !text_at(v, "checksum")) refuse("Asset reference missing file/checksum");
        Blob content = take(*file);
        return content ? Part{content, label} : Part{};
    }

    const Value& in_row(const AssetContainer::Rows& rows, const Value& row, std::string_view word) const { return row[key_of(rows.fields, word)]; }

    static Value undescribed(const AssetContainer::Rows& rows, const Value& row) {
        return besides(row, [&](const std::string& key) { return std::ranges::find(rows.fields, key, [](const auto& f) { return f.first; }) != rows.fields.end(); });
    }

    std::string row_name(const AssetContainer::Rows& rows, const Value& row, const char* what) const {
        const std::string key = key_of(rows.fields, "$name");
        const auto name = text_at(row, key);
        if (blank(name)) refuse(std::string(what) + " entry missing '" + key + "'");
        return *name;
    }

    void read_states() {
        const Value& list = at("$states");
        if (!list.array()) return;
        for (const Value& row : *list.array()) {
            State s;
            s.name = row_name(c_.states, row, "State");
            s.extra = undescribed(c_.states, row);
            out_.states.push_back(std::move(s));
        }
        if (c_.states.own() && !out_.states.empty()) find_default();
        for (std::size_t i = 0; i < out_.states.size(); ++i) {
            const Value& row = (*list.array())[i];
            if (c_.states.own()) read_own(out_.states[i], row, static_cast<int>(i) == out_.default_state);
            else out_.states[i].content = referred(in_row(c_.states, row, "$model"), kOriginal);
            read_clip(out_.states[i], in_row(c_.states, row, "$clip"));
        }
    }

    void find_default() {
        const std::string key = key_of(c_.fields, "$defaultState");
        const auto name = text_at(out_.manifest, key);
        if (!name) refuse("defaultStateName required when states present");
        for (std::size_t i = 0; i < out_.states.size(); ++i) {
            const auto same = [&](const State& s) { return s.name == out_.states[i].name; };
            if (std::ranges::count_if(out_.states, same) > 1) refuse("duplicate state name: " + out_.states[i].name);
        }
        const auto found = std::ranges::find(out_.states, *name, &State::name);
        if (found == out_.states.end()) refuse("defaultStateName '" + *name + "' is not in states[]");
        out_.default_state = static_cast<int>(found - out_.states.begin());
    }

    void read_own(State& s, const Value& row, bool usual) {
        if (const bool model = flag_of(in_row(c_.states, row, "$isModel")); model != out_.model) {
            const auto word = [](bool is) { return is ? "true" : "false"; };
            refuse("state '" + s.name + "' kind (model=" + word(model) + ") does not match " + c_.name + " payload kind (model=" + word(out_.model) + ")");
        }
        const std::string file = text_of(in_row(c_.states, row, "$file"));
        const Blob own = take(file);
        s.content = {usual ? out_.content.bytes : own, kOriginal};
        if (!s.content) refuse("State '" + s.name + "' missing entry " + file);
        if (usual) s.mesh = out_.mesh;  // the file's own is the default state's
        const Value& mesh = in_row(c_.states, row, "$mesh");
        if (c_.mesh.empty() || trimmed(text_of(mesh)).empty()) return;
        const Blob its = take(text_of(mesh));
        if (!s.mesh) s.mesh = its;
        if (!usual && !s.mesh) refuse("State '" + s.name + "' missing mesh entry " + text_of(mesh) + in_file());
    }

    void read_clip(State& s, const Value& v) {
        if (v.is_null()) return;
        const auto file = text_at(v, "file");
        const bool strict = c_.states.own();
        if (!strict && (!file || !text_at(v, "checksum"))) refuse("Animation reference missing file/checksum");
        const std::string name = file.value_or(entry_of(c_.states, s.name, c_.states.clip));
        const Blob clip = take(name);
        if (!clip && strict) refuse("State '" + s.name + "' missing clip entry " + name);
        if (!clip) return;
        const Value* loops = given(v, "loop");
        s.clip_loops = loops != nullptr && flag_of(*loops);
        s.clip = {clip, kOriginal};
        if (!c_.states.choose_loop) return;
        s.clip.label = text_at(v, "clipName").value_or(kOriginal);
        s.loop = s.clip_loops ? Loop::loop : Loop::once;
        if (const ClipInfo info = clip_info(*clip); info.says_loop) s.clip_loops = info.loop;
    }

    void read_variants() {
        const Value& list = at("$variants");
        if (!list.array()) return;
        for (const Value& row : *list.array()) {
            const std::string name = row_name(c_.variants, row, "Variant");
            out_.variants.push_back({name, referred(in_row(c_.variants, row, "$model"), kOriginal), undescribed(c_.variants, row)});
        }
    }

    void read_bindings() {
        if (const Value& list = at("$sounds"); list.array()) {
            for (const Value& v : *list.array()) {
                auto s = read_sound(v);
                if (!s) {
                    out_.odd_sounds.push_back(v);
                    continue;
                }
                if (s->embedded) {
                    const std::string file = text_of(v["file"]);
                    s->sample = {take(file), kOriginal};
                    // Where states have content of their own everything a manifest names must be there; else the row says what is missing.
                    if (!s->sample && c_.states.own()) refuse("Sound '" + s->event + "' missing entry " + file + in_file());
                }
                out_.sounds.push_back(std::move(*s));
            }
        }
        out_.fx = read_fx_bindings(at("$fx"), &out_.odd_fx);
    }

    // What older files have at the top, into the object it is in now. Where there is that object already, only it counts.
    void gather() {
        if (c_.gather_into.empty()) return;
        Object found;
        for (const std::string& key : c_.gathered) {
            if (const Value* v = given(out_.manifest, key)) found.emplace_back(key, *v);
            out_.manifest.erase(key);
        }
        if (found.empty()) return;
        std::string last;
        Value trial = out_.manifest;
        Value& holder = holder_of(trial, c_.gather_into, &last);
        if (holder.find(last) != nullptr) return;
        holder.set(last, std::move(found));
        out_.manifest = std::move(trial);
    }

    const AssetContainer& c_;
    const std::string& name_;
    std::vector<Entry> entries_;
    AssetState out_;
};

}  // namespace

std::vector<FxBinding> read_fx_bindings(const Value& list, Array* odd) {
    std::vector<FxBinding> out;
    if (!list.array()) return out;
    for (std::size_t i = 0; i < list.array()->size(); ++i) {
        try {
            out.push_back(read_fx((*list.array())[i]));
        } catch (const std::exception& e) {
            log_warning("Skipping invalid fx binding #{} in manifest: {}", i, e.what());
            if (odd) odd->push_back((*list.array())[i]);
        }
    }
    return out;
}

AssetState read_container(const AssetContainer& c, std::span<const std::byte> file, const std::string& name) { return Reading(c, file, name).read(); }

}  // namespace mason::editor::asset
