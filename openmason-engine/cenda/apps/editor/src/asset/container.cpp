#include "asset/container.hpp"

#include "asset/container_layout.hpp"
#include "omfx/omfx_internal.hpp"
#include "omo_json.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace mason::editor::asset {

namespace {

using cenda::omformat::ZipEntry;
using cenda::omformat::jackson::Writer;

constexpr const char* kExtensions = "extensions";

// A value within an object that is `depth` levels deep, laid out as Jackson does.
std::string laid_out(const Value& v, int depth) {
    const std::string text = write_json(v), margin(static_cast<std::size_t>(depth) * 2, ' ');
    std::string out;
    for (const char c : text) {
        out += c;
        if (c == '\n') out += margin;  // a line break inside a text is written as \n
    }
    return out;
}

Value refers_to(const std::string& file, const Blob& content) { return Object{{"file", file}, {"checksum", sha256(*content)}}; }

class Writing {
public:
    Writing(const AssetContainer& c, const AssetState& s) : c_(c), s_(s), own_(c.states.there() && c.states.own() && !s.states.empty()) {
        if (!s.main(c) || s.main(c)->empty()) throw std::runtime_error("This " + c.name + " has no " + (s.model ? "model" : "texture") + ".");
    }

    std::string manifest() {
        Writer w(false);
        w.begin_object();
        const Value kept = arranged();
        std::set<std::string, std::less<>> done{kExtensions};
        for (const auto& [key, field] : c_.fields) {
            done.insert(key);
            const auto [word, optional] = word_of(field);
            Value v = word.empty() ? field : filled(word);
            if (field.object()) v = kept[key].is_null() ? *field.find("keep") : kept[key];
            if (optional && v.is_null()) continue;
            w.key(key);
            w.raw(laid_out(v, 1));
        }
        write_others(w, kept, done);
        w.end_object();
        return w.take();
    }

    std::vector<ZipEntry> entries() {
        put(c_.manifest, manifest());
        put(s_.model ? c_.model : c_.texture, s_.main(c_));
        if (mesh()) put(c_.mesh, mesh());
        if (s_.character) put(c_.character, s_.character.bytes);
        for (std::size_t i = 0; i < s_.states.size(); ++i) {
            const State& s = s_.states[i];
            if (s.content && !usual(i)) put(entry_of(c_.states, s.name, content_entry()), s.content.bytes);
            if (s.mesh && own_ && !s_.model && !usual(i)) put(entry_of(c_.states, s.name, c_.states.mesh), s.mesh);
            if (s.clip) put(entry_of(c_.states, s.name, c_.states.clip), s.clip.bytes);
        }
        for (const Variant& v : s_.variants) {
            if (v.model) put(entry_of(c_.variants, v.name, c_.variants.model), v.model.bytes);
        }
        for (std::size_t i = 0; i < s_.sounds.size(); ++i) {
            if (s_.sounds[i].embedded) put(sound_files_[i], s_.sounds[i].sample.bytes);
        }
        for (const ZipEntry& e : s_.others) {
            if (!has(e.name)) entries_.push_back(e);
        }
        return std::move(entries_);
    }

private:
    bool usual(std::size_t row) const { return own_ && static_cast<int>(row) == s_.default_state; }
    const std::string& content_entry() const { return s_.model ? c_.states.model : c_.states.texture; }
    const Blob& mesh() const {
        static const Blob kNone;
        if (c_.mesh.empty() || s_.model) return kNone;
        return own_ ? s_.states[static_cast<std::size_t>(s_.default_state)].mesh : s_.mesh;
    }

    bool has(const std::string& name) const { return std::ranges::find(entries_, name, &ZipEntry::name) != entries_.end(); }
    void put(const std::string& name, const Blob& content) {
        if (!content) throw std::runtime_error("Nothing is there for " + name + ".");
        put(name, *content);
    }
    void put(const std::string& name, const std::string& content) {
        const std::span<const std::byte> bytes = std::as_bytes(std::span(content));
        entries_.push_back({name, {bytes.begin(), bytes.end()}, content.starts_with("PK")});  // a ZIP hardly gets smaller
    }

    Value filled(std::string_view word) const {
        if (word == "$id") return trimmed(s_.id);
        if (word == "$name") return trimmed(s_.name);
        if (word == "$type") return s_.type;
        if (word == "$pack") return trimmed(s_.pack);
        if (word == "$author") return trimmed(s_.author);
        if (word == "$description") return trimmed(s_.description).empty() ? Value() : Value(s_.description);
        if (word == "$created") return s_.created.empty() ? instant_now() : s_.created;
        if (word == "$checksum") return sha256(*s_.main(c_));
        if (word == "$model") return s_.model ? Value(c_.model) : Value();
        if (word == "$texture") return s_.model ? Value() : Value(c_.texture);
        if (word == "$mesh") return mesh() ? Value(c_.mesh) : Value();
        if (word == "$meshChecksum") return mesh() ? Value(sha256(*mesh())) : Value();
        if (word == "$defaultState") return own_ ? Value(trimmed(s_.states[static_cast<std::size_t>(s_.default_state)].name)) : Value();
        if (word == "$states") return states();
        if (word == "$variants") return variants();
        if (word == "$sounds") return sounds();
        if (word == "$fx") return fx();
        if (word == "$character") return s_.character ? refers_to(c_.character, s_.character.bytes) : Value();
        throw std::invalid_argument("nothing is called " + std::string(word));
    }

    template <typename Fill>
    static Value row(const AssetContainer::Rows& rows, const Value& extra, const Fill& fill) {
        Object out;
        for (const auto& [key, field] : rows.fields) {
            const auto [word, optional] = word_of(field);
            Value v = word.empty() ? field : fill(word);
            if (!optional || !v.is_null()) out.emplace_back(key, std::move(v));
        }
        return with(std::move(out), extra);
    }
    static Object with(Object fields, const Value& extra) {
        if (extra.object()) fields.insert(fields.end(), extra.object()->begin(), extra.object()->end());
        return fields;
    }

    Value states() const {
        if (s_.states.empty() && !key_of(c_.fields, "$defaultState").empty()) return {};
        Array out;
        for (const State& s : s_.states) {
            const std::string file = entry_of(c_.states, s.name, content_entry());
            const bool meshed = s.mesh && own_ && !s_.model;
            out.push_back(row(c_.states, s.extra, [&](std::string_view word) -> Value {
                if (word == "$name") return trimmed(s.name);
                if (word == "$file") return file;
                if (word == "$isModel") return s_.model;
                if (word == "$checksum") return s.content ? Value(sha256(*s.content.bytes)) : Value();
                if (word == "$mesh") return meshed ? Value(entry_of(c_.states, s.name, c_.states.mesh)) : Value();
                if (word == "$meshChecksum") return meshed ? Value(sha256(*s.mesh)) : Value();
                if (word == "$model") return s.content ? refers_to(file, s.content.bytes) : Value();
                return s.clip ? clip(s) : Value();
            }));
        }
        return out;
    }

    Value clip(const State& s) const {
        const ClipInfo info = clip_info(*s.clip.bytes);
        Array parts;
        for (const std::string& part : info.parts) parts.emplace_back(part);
        const bool named = info.name && !trimmed(*info.name).empty();
        Object out = *refers_to(entry_of(c_.states, s.name, c_.states.clip), s.clip.bytes).object();
        out.emplace_back("clipName", named ? *info.name : trimmed(s.name));
        out.emplace_back("duration", as_written(info.duration));
        out.emplace_back("fps", as_written(info.fps));
        out.emplace_back("loop", c_.states.choose_loop ? s.loops() : info.loop);
        out.emplace_back("requiredParts", std::move(parts));
        return out;
    }

    Value variants() const {
        Array out;
        for (const Variant& v : s_.variants) {
            const std::string file = entry_of(c_.variants, v.name, c_.variants.model);
            out.push_back(row(c_.variants, v.extra, [&](std::string_view word) -> Value {
                if (word == "$name") return trimmed(v.name);
                if (word == "$file") return file;
                if (word == "$isModel") return true;
                if (word == "$model") return v.model ? refers_to(file, v.model.bytes) : Value();
                return word == "$checksum" && v.model ? Value(sha256(*v.model.bytes)) : Value();
            }));
        }
        return out;
    }

    Value sounds() const {
        if (s_.sounds.empty() && s_.odd_sounds.empty()) return {};
        Array out;
        for (std::size_t i = 0; i < s_.sounds.size(); ++i) {
            const Sound& s = s_.sounds[i];
            const bool there = s.embedded && s.sample;
            Object fields{{"event", trimmed(s.event)},
                                 {"file", s.embedded ? Value(sound_files_[i]) : Value()},
                                 {"checksum", there ? Value(sha256(*s.sample.bytes)) : Value()},
                                 {"resource", s.embedded ? Value() : Value(trimmed(s.resource))},
                                 {"volume", as_written(s.volume)},
                                 {"pitchMin", as_written(s.pitch_min)},
                                 {"pitchMax", as_written(s.pitch_max)},
                                 {"variation", s.variation}};
            out.push_back(with(std::move(fields), s.extra));
        }
        out.insert(out.end(), s_.odd_sounds.begin(), s_.odd_sounds.end());
        return out;
    }

    Value fx() const {
        Array out;
        for (const FxBinding& b : s_.fx) {
            Object o{{"event", trimmed(b.event)}, {"fx", trimmed(b.fx)}};
            if (std::ranges::any_of(b.offset, [](float v) { return v != 0; })) o.emplace_back("offset", numbers(b.offset));
            Value params;
            for (const FxBinding::Param& p : b.params) {
                const std::span<const float> values = std::span(p.values).first(static_cast<std::size_t>(p.components));
                params.set(trimmed(p.name), values.size() == 1 ? Value(as_written(values[0])) : numbers(values));
            }
            if (params.object()) o.emplace_back("params", std::move(params));
            if (b.tint) o.emplace_back("tintFromTexture", true);
            out.push_back(with(std::move(o), b.extra));
        }
        out.insert(out.end(), s_.odd_fx.begin(), s_.odd_fx.end());
        return out.empty() ? Value() : Value(std::move(out));
    }
    static Value numbers(std::span<const float> values) {
        Array out;
        for (const float v : values) out.emplace_back(as_written(v));
        return out;
    }

    // The manifest with the gathered fields in their order, and without that object when nothing is in it.
    Value arranged() const {
        Value out = s_.manifest;
        const Value& there = out.at_pointer(c_.gather_into);
        if (c_.gather_into.empty() || !there.object()) return out;
        Object fields;
        for (const std::string& key : c_.gathered) {
            if (const Value* v = there.find(key); v != nullptr && !v->is_null()) fields.emplace_back(key, *v);
        }
        for (const Field& f : *there.object()) {
            if (std::ranges::find(c_.gathered, f.first) == c_.gathered.end()) fields.push_back(f);
        }
        std::string last;
        Value& holder = holder_of(out, c_.gather_into, &last);
        if (fields.empty()) holder.erase(last);
        else holder.set(last, std::move(fields));
        return out;
    }

    // Fields nobody described, then the extensions: word for word where they are what was read.
    void write_others(Writer& w, const Value& kept, const std::set<std::string, std::less<>>& done) const {
        const auto read = cenda::omformat::omfx::detail::raw_members(s_.manifest_text ? *s_.manifest_text : "");
        const auto as_read = [](const auto& texts, const Field& f) {
            const auto it = std::ranges::find(texts, f.first, [](const auto& t) { return t.first; });
            return it != texts.end() && parse_json(it->second) == f.second ? it->second : "";
        };
        for (const Field& f : *kept.object()) {
            if (done.contains(f.first) || f.second.is_null()) continue;
            const std::string text = as_read(read, f);
            w.key(f.first);
            w.raw(text.empty() ? laid_out(f.second, 1) : text);
        }
        const Value& extensions = kept[kExtensions];
        if (!extensions.object() || extensions.object()->empty()) return;
        const auto whole = std::ranges::find(read, kExtensions, [](const auto& t) { return t.first; });
        const auto each = cenda::omformat::omfx::detail::raw_members(whole == read.end() ? "" : whole->second);
        w.key(kExtensions);
        w.begin_object();
        for (const Field& f : *extensions.object()) {
            // The one with the gathered fields is written by the sections each time, so it is never the text that was read.
            const std::string text = c_.gather_into == std::string("/") + kExtensions + "/" + f.first ? "" : as_read(each, f);
            w.key(f.first);
            w.raw(text.empty() ? laid_out(f.second, 2) : text);
        }
        w.end_object();
    }

    const AssetContainer& c_;
    const AssetState& s_;
    const bool own_;  // the default state's content is the file's
    const std::vector<std::string> sound_files_ = sound_entries(c_, s_);
    std::vector<ZipEntry> entries_;
};

}  // namespace

std::vector<std::string> sound_entries(const AssetContainer& c, const AssetState& s) {
    std::vector<std::string> out;
    std::map<std::string, int> count;
    for (const Sound& sound : s.sounds) {
        const std::string event = trimmed(sound.event), extension = trimmed(sound.extension).empty() ? "wav" : sound.extension;
        out.push_back(sound.embedded ? c.sounds + event + "_" + std::to_string(count[event]++) + "." + extension : "");
    }
    return out;
}

std::string write_manifest(const AssetContainer& c, const AssetState& s) { return Writing(c, s).manifest(); }

std::string write_container(const AssetContainer& c, const AssetState& s) {
    const std::vector<std::byte> out = cenda::omformat::write_zip(Writing(c, s).entries());
    return {reinterpret_cast<const char*>(out.data()), out.size()};
}

std::string sha256(const std::string& bytes) { return cenda::omformat::omfx::detail::sha256(std::as_bytes(std::span(bytes))); }

std::string folder_part(const AssetContainer& c, const AssetState& s) {
    const std::string_view key = std::string_view(c.folder_by).substr(c.folder_by.empty() ? 0 : 1);
    const auto field = std::ranges::find(c.fields, key, [](const auto& f) { return std::string_view(f.first); });
    if (field == c.fields.end()) return s.manifest.at_pointer(c.folder_by).as_string();
    if (word_of(field->second).word == "$type") return s.type;
    const Value& there = s.manifest.at_pointer(c.folder_by);
    const Value* usual = field->second.find("keep");
    return there.is_null() && usual != nullptr ? usual->as_string() : there.as_string();
}

}  // namespace mason::editor::asset
