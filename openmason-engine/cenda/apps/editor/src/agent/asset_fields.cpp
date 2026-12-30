#include "agent/asset_fields.hpp"

#include "asset/container.hpp"
#include "asset/container_layout.hpp"
#include "asset/manifest_values.hpp"

#include <algorithm>
#include <charconv>

namespace mason::editor::agent {

using asset::shown, asset::trimmed;

namespace {

bool blank(const std::string& s) { return trimmed(s).empty(); }

void check_sound(const asset::Sound& s) {
    if (!(s.volume > 0)) throw Refusal("sound volume must be > 0, got " + shown(s.volume));
    if (!(s.pitch_min > 0) || s.pitch_max < s.pitch_min) {
        throw Refusal("sound pitch range must satisfy 0 < pitchMin <= pitchMax, got [" + shown(s.pitch_min) + ", " + shown(s.pitch_max) + "]");
    }
}

asset::Sound sound_of(const Value& v) {
    asset::Sound s;
    s.event = field_text(v, "event", "");
    s.resource = field_text(v, "resource", field_text(v, "resourcePath", ""));
    s.volume = static_cast<float>(field_number(v, "volume", 1));
    s.pitch_min = static_cast<float>(field_number(v, "pitchMin", 1));
    s.pitch_max = static_cast<float>(field_number(v, "pitchMax", 1));
    s.variation = field_flag(v, "variation", false);
    if (s.event.empty()) throw Refusal("sound event cannot be blank");
    return s;
}

std::string extension_of(const std::string& file) {
    const std::size_t dot = file.rfind('.');
    return dot == std::string::npos || dot + 1 == file.size() ? "wav" : file.substr(dot + 1);
}

}  // namespace

std::string field_text(const Value& v, std::string_view key, std::string_view usual) {
    const std::string text = trimmed(asset::text_at(v, key).value_or(""));
    return text.empty() ? std::string(usual) : text;
}

double field_number(const Value& v, std::string_view key, double usual) {
    const Value* const n = asset::given(v, key);
    if (!n || n->array() || n->object()) return usual;
    if (!n->string()) return asset::number_of(*n);
    const std::string text = trimmed(*n->string());
    double out = usual;
    const auto end = std::from_chars(text.data(), text.data() + text.size(), out);
    return end.ec == std::errc{} && end.ptr == text.data() + text.size() ? out : usual;
}

bool field_flag(const Value& v, std::string_view key, bool usual) {
    const Value* const f = asset::given(v, key);
    if (!f || f->array() || f->object()) return usual;
    if (const std::string* const text = f->string()) return trimmed(*text) == "true" || (trimmed(*text) != "false" && usual);
    return asset::flag_of(*f);
}

std::string type_named(const AssetContainer& c, const std::string& name) {
    const auto named = [&](const std::string& wanted) { return std::ranges::find_if(c.types, [&](const AssetContainer::Type& t) { return lower(t.id) == lower(wanted); }); };
    if (const auto at = named(name); at != c.types.end()) return at->id;
    if (const auto other = named("other"); other != c.types.end()) return other->id;
    std::vector<std::string> known;
    for (const AssetContainer::Type& t : c.types) known.push_back(t.id);
    throw invalid_choice(asset::key_of(c.fields, "$type"), name, known);
}

std::vector<asset::Sound> patched_sounds(const AssetContainer& c, const asset::AssetState& s, const Value& list) {
    std::vector<asset::Sound> out;
    const std::vector<std::string> embedded = asset::sound_entries(c, s);
    for (const Value& v : list.array() ? *list.array() : Array{}) {
        const std::string file = field_text(v, "filename", "");
        const auto prior = file.empty() ? embedded.end() : std::ranges::find(embedded, file);
        if (!file.empty() && prior == embedded.end()) {
            throw Refusal("sound '" + file + "' is not embedded in this asset — reference an existing filename or use resource:<classpath>");
        }
        asset::Sound sound = sound_of(v);
        if (file.empty() == blank(sound.resource)) {
            const auto or_null = [](const std::string& text) { return text.empty() ? std::string("null") : text; };
            throw Refusal("sound def for event '" + sound.event + "' must carry exactly one of an embedded file or a resource path (got file=" + or_null(file) +
                          ", resource=" + or_null(sound.resource) + ")");
        }
        check_sound(sound);
        if (!file.empty()) {
            const asset::Sound& old = s.sounds[static_cast<std::size_t>(prior - embedded.begin())];
            sound.embedded = true, sound.sample = old.sample, sound.extension = old.extension, sound.extra = old.extra;
        }
        out.push_back(std::move(sound));
    }
    return out;
}

std::vector<asset::Sound> new_sounds(const FileWriter& files, const Value& list) {
    std::vector<asset::Sound> out;
    for (const Value& v : list.array() ? *list.array() : Array{}) {
        const Value* const file = asset::given(v, "file");
        const fs::path source = file ? files.sandbox().existing(asset::text_of(*file)) : fs::path();
        asset::Sound sound = sound_of(v);
        if (source.empty() == blank(sound.resource)) {
            throw Refusal("sound spec for event '" + sound.event + "' must supply exactly one of a source file to embed or a resource path to reference");
        }
        check_sound(sound);
        if (!source.empty()) {
            auto content = read_file(source);
            if (!content) throw Refusal("cannot read " + to_utf8(source));
            sound.embedded = true;
            sound.sample = {asset::blob(*std::move(content)), to_utf8(source.filename())};
            sound.extension = extension_of(to_utf8(source.filename()));
        }
        out.push_back(std::move(sound));
    }
    return out;
}

std::string number_field(const NumericIds& n) {
    std::string out = n.number.front().substr(1);
    std::ranges::replace(out, '/', '.');
    return out;
}

Fields outcome(const WriteOutcome& o, std::string_view verb) {
    Fields out;
    out.add(verb, o.ok).add("status", o.status).unless_empty("path", o.path).unless_empty("root", o.root);
    return out.maybe("overwritten", o.overwritten).maybe("promptedUser", o.prompted).unless_empty("reason", o.reason).unless_empty("message", o.message);
}

}  // namespace mason::editor::agent
