#include "fx/fx_container.hpp"

#include "fx/fx_document.hpp"
#include "omfx/omfx_internal.hpp"
#include "omformat/zip_archive.hpp"
#include "omo_json.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace mason::editor::fx {

namespace {

using cenda::omformat::ZipEntry;
using cenda::omformat::jackson::Writer;

constexpr const char *kManifest = "manifest.json", *kEngineFormat = "openmason.fx";
constexpr int kEngineVersion = 2;

omfx::Bytes bytes_of(std::string_view text) {
    const auto* from = reinterpret_cast<const std::byte*>(text.data());
    return {from, from + text.size()};
}
std::string_view text_of(const omfx::Bytes& b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }

// Of all entries by their names: each name, a zero, its length in 8 bytes with the highest first, and what is in it.
std::string checksum(const std::vector<ZipEntry>& entries) {
    std::vector<const ZipEntry*> sorted;
    for (const ZipEntry& e : entries) sorted.push_back(&e);
    std::ranges::sort(sorted, {}, &ZipEntry::name);
    omfx::Bytes all;
    for (const ZipEntry* e : sorted) {
        const omfx::Bytes name = bytes_of(e->name);
        all.insert(all.end(), name.begin(), name.end());
        all.push_back(std::byte{0});
        for (int shift = 56; shift >= 0; shift -= 8) all.push_back(static_cast<std::byte>(std::uint64_t{e->data.size()} >> shift));
        all.insert(all.end(), e->data.begin(), e->data.end());
    }
    return omfx::detail::sha256(all);
}

using RawFields = std::vector<std::pair<std::string, std::string>>;  // with the exact text of their values

void write_raw(Writer& w, const RawFields& fields) {
    for (const auto& [key, json] : fields) {
        w.key(key);
        w.raw(json);
    }
}

void write_extensions(Writer& w, const RawFields& extensions) {
    if (extensions.empty()) return;
    w.key("extensions");
    w.begin_object();
    write_raw(w, extensions);
    w.end_object();
}

void write_value(Writer& w, const Value& v) {
    if (const bool* b = v.boolean()) w.boolean(*b);
    else if (v.is_integer()) w.integer(v.as_integer(0));
    else if (v.is_number()) w.number(v.as_number(0));
    else w.string(v.as_string());
}

bool is_word(const Value& v) { return v.string() && v.string()->starts_with('$'); }

}  // namespace

std::string object_id(const std::string& fx, const std::string& name_space) {
    const std::size_t colon = fx.find(':');
    std::string id = fx;
    if (colon == std::string::npos || colon == 0) {
        const std::string name = trimmed(fx);
        if (name.empty()) throw std::invalid_argument("FX id is blank");
        id = name_space + ":";
        for (const char c : name) {
            // One '_' for each character, not for each of its bytes.
            if ((static_cast<unsigned char>(c) & 0xC0U) == 0x80U) continue;
            const char small = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
            id += (small >= 'a' && small <= 'z') || (small >= '0' && small <= '9') || small == '_' ? small : '_';
        }
    }
    const std::size_t at = id.find(':');
    if (at == 0 || at == id.size() - 1 || id.find(':', at + 1) != std::string::npos || id != trimmed(id)) {
        throw std::invalid_argument("objectId must be '<namespace>:<name>': '" + id + "'");
    }
    return id;
}

omfx::Bytes write_container(const FxContainer& c, const omfx::Document& d, const std::string& name_space) {
    std::vector<ZipEntry> entries = cenda::omformat::read_zip(omfx::write(d));
    std::erase_if(entries, [](const ZipEntry& e) { return e.name == kManifest; });

    Writer w(false);
    w.begin_object();
    for (const auto& [key, v] : c.manifest) {
        // A field the document brings along by that name counts, as in every format of the engine.
        if (std::ranges::find(d.foreign_fields, key, &std::pair<std::string, std::string>::first) != d.foreign_fields.end()) continue;
        w.key(key);
        if (!is_word(v)) write_value(w, v);
        else if (*v.string() == "$id") w.string(d.system.name);
        else if (*v.string() == "$objectId") w.string(object_id(d.system.name, name_space));
        else if (*v.string() == "$author") w.string(d.author);
        else if (*v.string() == "$format") w.string(kEngineFormat);
        else if (*v.string() == "$formatVersion") w.integer(kEngineVersion);
        else if (*v.string() == "$checksum") w.string(checksum(entries));
        else throw std::invalid_argument("nothing is called " + *v.string());
    }
    write_raw(w, d.foreign_fields);
    write_extensions(w, d.extensions);
    w.end_object();
    entries.insert(entries.begin(), ZipEntry{kManifest, bytes_of(w.take()), false});
    return cenda::omformat::write_zip(entries);
}

ShippedFx read_container(const FxContainer& c, std::span<const std::byte> file) {
    std::vector<ZipEntry> entries = cenda::omformat::read_zip(file);
    const auto found = std::ranges::find(entries, kManifest, &ZipEntry::name);
    if (found == entries.end()) throw std::runtime_error("not an " + c.extension + " archive: " + kManifest + " is missing");
    const std::string text(text_of(found->data));
    entries.erase(found);
    std::string error;
    const auto manifest = parse_json(text, &error);
    if (!manifest) throw std::runtime_error(std::string(kManifest) + ": not valid JSON: " + error);
    if (!manifest->object()) throw std::runtime_error(std::string(kManifest) + " must be a JSON object");

    // What stands there for each word, and the fields that always say the same.
    std::string id, object, author;
    std::set<std::string> own{"extensions"};
    const auto refuse = [&](const std::string& why) { throw std::runtime_error(std::string(kManifest) + ": " + why); };
    for (const auto& [key, wanted] : c.manifest) {
        own.insert(key);
        const Value& v = (*manifest)[key];
        const std::string word = is_word(wanted) ? *wanted.string() : "";
        if (word == "$author") {
            author = v.as_string();
        } else if (word == "$formatVersion") {
            if (!v.is_integer()) refuse("'" + key + "' must be an integer");
            if (v.as_integer(0) > kEngineVersion) refuse("FX version " + std::to_string(v.as_integer(0)) + " is newer than this editor reads (" + std::to_string(kEngineVersion) + ")");
        } else if (word.empty() || word == "$format") {
            const Value is = word.empty() ? wanted : Value(kEngineFormat);
            if (v != is) refuse("'" + key + "' must be " + write_json(is) + ", not " + write_json(v));
        } else {
            if (trimmed(v.as_string()).empty()) refuse("'" + key + "' must be a non-blank string");
            if (word == "$id") id = *v.string();
            if (word == "$objectId") object = *v.string();
            if (word == "$checksum" && lower(*v.string()) != checksum(entries)) {
                refuse("checksum mismatch (archive damaged or edited by hand): expected " + *v.string() + ", it is " + checksum(entries));
            }
        }
    }
    if (id.empty()) id = object.substr(object.find(':') + 1);  // npos + 1 is 0
    if (id.empty()) refuse("it names no FX");

    // The .omfx it was made from.
    RawFields foreign, extensions;
    for (auto& [key, json] : omfx::detail::raw_members(text)) {
        if (key == "extensions") extensions = omfx::detail::raw_members(json);
        else if (!own.contains(key) && json != "null") foreign.emplace_back(key, json);
    }
    Writer w(false);
    w.begin_object();
    w.field("format", kEngineFormat);
    w.field_int("version", kEngineVersion);
    w.field("id", id);
    w.field("author", author);
    write_raw(w, foreign);
    write_extensions(w, extensions);
    w.end_object();
    entries.insert(entries.begin(), ZipEntry{kManifest, bytes_of(w.take()), false});
    return {object.empty() ? id : object, omfx::read(cenda::omformat::write_zip(entries), check_effect)};
}

}  // namespace mason::editor::fx
