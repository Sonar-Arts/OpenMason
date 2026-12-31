// A game's own container around an FX document (omformat/omfx_container.hpp).

#include "omformat/omfx_container.hpp"

#include "omfx_internal.hpp"

#include <algorithm>
#include <set>

namespace cenda::omformat::omfx {

using namespace detail;

namespace {

using Constant = Container::Constant;

const std::string* word(const Constant& c) {
    const auto* text = std::get_if<std::string>(&c);
    return text != nullptr && text->starts_with('$') ? text : nullptr;
}

void write_constant(jackson::Writer& w, const Constant& c) {
    if (const auto* text = std::get_if<std::string>(&c)) w.string(*text);
    else if (const auto* whole = std::get_if<std::int64_t>(&c)) w.integer(*whole);
    else if (const auto* real = std::get_if<double>(&c)) w.number(*real);
    else w.boolean(std::get<bool>(c));
}

std::string text_of_constant(const Constant& c) {
    jackson::Writer w(false);
    write_constant(w, c);
    return w.take();
}

std::string text_of_value(yyjson_val* v) {
    if (v == nullptr) return "null";
    const json::CharPtr text(yyjson_val_write(v, YYJSON_WRITE_NOFLAG, nullptr));
    return text ? text.get() : "?";
}

bool is(yyjson_val* v, const Constant& c) {
    if (const auto* text = std::get_if<std::string>(&c)) return yyjson_equals_strn(v, text->data(), text->size());
    if (const auto* whole = std::get_if<std::int64_t>(&c)) return yyjson_is_int(v) && yyjson_get_sint(v) == *whole;
    if (const auto* real = std::get_if<double>(&c)) return yyjson_is_num(v) && yyjson_get_num(v) == *real;
    return yyjson_is_bool(v) && yyjson_get_bool(v) == std::get<bool>(c);
}

std::string text_member(yyjson_val* v) {
    return yyjson_is_str(v) ? std::string(yyjson_get_str(v), yyjson_get_len(v)) : std::string();
}

void check_object_id(const std::string& id) {
    const std::size_t at = id.find(':');
    if (at == std::string::npos || at == 0 || at == id.size() - 1 || id.find(':', at + 1) != std::string::npos || id != trimmed(id)) {
        refuse("objectId must be '<namespace>:<name>': '", id, "'");
    }
}

// Of all files by their names: each name, a zero, its length in 8 bytes with the highest first, and what is in it.
class Checksum {
public:
    void add(const std::string& name, const Bytes& data) {
        const Bytes text = bytes_of(name);
        all_.insert(all_.end(), text.begin(), text.end());
        all_.push_back(std::byte{0});
        for (unsigned shift = 64; shift > 0; shift -= 8) all_.push_back(static_cast<std::byte>(std::uint64_t{data.size()} >> (shift - 8)));
        all_.insert(all_.end(), data.begin(), data.end());
    }
    [[nodiscard]] std::string hex() const { return sha256(all_); }

private:
    Bytes all_;
};

}  // namespace

Container read_container_description(std::string_view text) {
    const json::DocPtr doc = parse(text, "FX container");
    yyjson_val* root = yyjson_doc_get_root(doc.get());
    Container out;
    out.extension = text_member(yyjson_obj_get(root, "extension"));
    out.name_space = text_member(yyjson_obj_get(root, "namespace"));
    if (!out.extension.starts_with('.')) throw format_error("FX container: 'extension' must begin with a dot");
    yyjson_val* manifest = yyjson_obj_get(root, "manifest");
    if (yyjson_obj_size(manifest) == 0) throw format_error("FX container: 'manifest' must be an object with fields");
    std::size_t i = 0, n = 0;
    yyjson_val *key = nullptr, *v = nullptr;
    yyjson_obj_foreach(manifest, i, n, key, v) {
        const std::string name = text_member(key);
        const auto refuse_field = [&](const std::string& why) { throw format_error("FX container: manifest/" + name + why); };
        if (name == "extensions") refuse_field(" comes from the FX itself");
        Constant c;
        if (yyjson_is_str(v)) c = text_member(v);
        else if (yyjson_is_int(v)) c = yyjson_get_sint(v);
        else if (yyjson_is_num(v)) c = yyjson_get_num(v);
        else if (yyjson_is_bool(v)) c = yyjson_get_bool(v);
        else refuse_field(" must be a text, a number, true or false");
        if (const std::string* w = word(c)) {
            if (std::find(std::begin(Container::kWords), std::end(Container::kWords), *w) == std::end(Container::kWords)) {
                refuse_field(": nothing is called " + *w);
            }
        }
        out.manifest.emplace_back(name, std::move(c));
    }
    return out;
}

std::string object_id(const std::string& fx, const std::string& name_space) {
    const std::size_t colon = fx.find(':');
    std::string id = fx;
    if (colon == std::string::npos || colon == 0) {
        const std::string name = trimmed(fx);
        if (name.empty()) refuse("FX id is blank");
        id = name_space + ":";
        for (const char c : name) {
            // One '_' for each character, not for each of its bytes.
            if ((static_cast<unsigned char>(c) & 0xC0U) == 0x80U) continue;
            const char low = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
            id += (low >= 'a' && low <= 'z') || (low >= '0' && low <= '9') || low == '_' ? low : '_';
        }
    }
    check_object_id(id);
    return id;
}

Bytes write_container(const Container& c, const Document& d) {
    std::vector<ZipEntry> entries = entries_for(d);
    Files payload;  // by name, as the checksum goes over them
    for (std::size_t i = 1; i < entries.size(); i++) {
        payload.emplace(entries[i].name, entries[i].data);
        entries[i].precompressed = false;
    }
    Checksum sum;
    for (const auto& [name, data] : payload) sum.add(name, data);

    jackson::Writer w(false);
    w.begin_object();
    for (const auto& [key, constant] : c.manifest) {
        // A field the document brings along by that name counts, as in every format of the engine.
        if (std::find_if(d.foreign_fields.begin(), d.foreign_fields.end(), [&, &name = key](const auto& f) { return f.first == name; })
            != d.foreign_fields.end()) {
            continue;
        }
        w.key(key);
        const std::string* what = word(constant);
        if (what == nullptr) write_constant(w, constant);
        else if (*what == "$id") w.string(d.system.name);
        else if (*what == "$objectId") w.string(object_id(d.system.name, c.name_space));
        else if (*what == "$author") w.string(d.author);
        else if (*what == "$format") w.string(kFormat);
        else if (*what == "$formatVersion") w.integer(kVersion);
        else if (*what == "$checksum") w.string(sum.hex());
        else refuse("nothing is called ", *what);
    }
    write_foreign(w, d);
    w.end_object();
    entries[0].data = bytes_of(w.take());
    return write_zip(entries);
}

ContainedFx read_container(const Container& c, std::span<const std::byte> file, const EffectCheck& check) {
    Files entries = entries_of(file, c.extension);
    const auto found = entries.find(kManifest);
    if (found == entries.end()) throw format_error("not an " + c.extension + " archive: " + kManifest + " is missing");
    const Bytes manifest_bytes = std::move(found->second);
    entries.erase(found);
    const std::string_view text = text_of(manifest_bytes);
    const json::DocPtr doc = parse(text, kManifest);
    yyjson_val* manifest = yyjson_doc_get_root(doc.get());
    const auto refuse_manifest = [](const std::string& why) { throw format_error(std::string(kManifest) + ": " + why); };

    // What stands there for each word, and the fields that always say the same.
    std::string id, object, author;
    std::set<std::string> own{"extensions"};
    for (const auto& [key, wanted] : c.manifest) {
        own.insert(key);
        yyjson_val* v = yyjson_obj_getn(manifest, key.data(), key.size());
        const std::string* what = word(wanted);
        if (what == nullptr || *what == "$format") {
            const Constant constant = what == nullptr ? wanted : Constant(std::string(kFormat));
            if (!is(v, constant)) refuse_manifest(cat("'", key, "' must be ", text_of_constant(constant), ", not ", text_of_value(v)));
        } else if (*what == "$author") {
            author = text_member(v);
        } else if (*what == "$formatVersion") {
            if (!yyjson_is_int(v)) refuse_manifest(cat("'", key, "' must be an integer"));
            if (yyjson_get_sint(v) > kVersion) {
                refuse_manifest(cat("FX version ", yyjson_get_sint(v), " is newer than this engine reads (", kVersion, ")"));
            }
        } else {
            const std::string said = text_member(v);
            if (blank(said)) refuse_manifest(cat("'", key, "' must be a non-blank string"));
            if (*what == "$id") id = said;
            if (*what == "$objectId") object = said;
            if (*what == "$checksum") {
                Checksum sum;
                for (const auto& [name, data] : entries) sum.add(name, data);
                const std::string is_now = sum.hex();
                if (lower(said) != is_now) {
                    refuse_manifest(cat("checksum mismatch (archive damaged or edited by hand): expected ", said, ", it is ", is_now));
                }
            }
        }
    }
    if (id.empty()) id = object.substr(object.find(':') + 1);  // npos + 1 is 0
    if (id.empty()) refuse_manifest("it names no FX");
    if (!object.empty()) {
        try {
            check_object_id(object);
        } catch (const std::invalid_argument& e) {
            refuse_manifest(e.what());
        }
    }

    // The manifest of the .omfx it was made from.
    Document foreign;
    for (auto& [key, value] : raw_members(text)) {
        if (key == "extensions") foreign.extensions = raw_members(value);
        else if (!own.contains(key) && value != "null") foreign.foreign_fields.emplace_back(key, value);
    }
    jackson::Writer w(false);
    w.begin_object();
    w.field("format", kFormat);
    w.field_int("version", kVersion);
    w.field("id", id);
    w.field("author", author);
    write_foreign(w, foreign);
    w.end_object();
    entries.emplace(kManifest, bytes_of(w.take()));
    return {object.empty() ? id : object, document_of(entries, check)};
}

}  // namespace cenda::omformat::omfx
