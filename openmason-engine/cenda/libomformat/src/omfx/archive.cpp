// The .omfx archive, its editable text, and libraries of version 1 (omformat/omfx.hpp).

#include "omfx_internal.hpp"

#include "../import/import_internal.hpp"

#include "omformat/omo.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstring>
#include <set>

namespace cenda::omformat::omfx {

using namespace detail;

namespace detail {

void check_entry_name(const std::string& name) {
    if (name.empty()) refuse(".omfx entry with an empty name");
    if (name.front() == '/' || name.find_first_of(std::string_view("\\:\0", 3)) != std::string::npos) {
        refuse(".omfx entry '", name, "' is not a relative '/'-separated path");
    }
    for (std::size_t from = 0; from <= name.size();) {
        const std::size_t to = std::min(name.find('/', from), name.size());
        const std::string_view segment = std::string_view(name).substr(from, to - from);
        if (segment.empty() || segment == "." || segment == "..") {
            refuse(".omfx entry '", name, "' has an empty, '.' or '..' segment");
        }
        from = to + 1;
    }
}

bool is_reserved(const std::string& path) {
    return path == kManifest || path == kSystem || path.starts_with(kGraphs) || path.starts_with(kTextures)
           || path.starts_with(kSounds);
}

bool is_sound_path(const std::string& path) {
    if (!path.starts_with(kSounds)) return false;
    try {
        check_entry_name(path);
        return true;
    } catch (const std::invalid_argument&) {
        return false;
    }
}

// FIPS 180-4.
std::string sha256(std::span<const std::byte> data) {
    static constexpr std::uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
        0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
        0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::array<std::uint32_t, 8> h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::vector<unsigned char> m(data.size());
    if (!data.empty()) std::memcpy(m.data(), data.data(), data.size());
    m.push_back(0x80);
    while (m.size() % 64 != 56) m.push_back(0);
    const std::uint64_t bits = static_cast<std::uint64_t>(data.size()) * 8;
    for (int shift = 56; shift >= 0; shift -= 8) m.push_back(static_cast<unsigned char>(bits >> static_cast<unsigned>(shift)));
    for (std::size_t block = 0; block < m.size(); block += 64) {
        std::uint32_t w[64];
        for (std::size_t i = 0; i < 16; i++) {
            const unsigned char* b = &m[block + i * 4];
            w[i] = (std::uint32_t{b[0]} << 24U) | (std::uint32_t{b[1]} << 16U) | (std::uint32_t{b[2]} << 8U) | b[3];
        }
        for (std::size_t i = 16; i < 64; i++) {
            const std::uint32_t a = w[i - 15], b = w[i - 2];
            w[i] = w[i - 16] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ (a >> 3U)) + w[i - 7]
                   + (std::rotr(b, 17) ^ std::rotr(b, 19) ^ (b >> 10U));
        }
        std::array<std::uint32_t, 8> v = h;
        for (std::size_t i = 0; i < 64; i++) {
            const std::uint32_t t1 = v[7] + (std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25))
                                     + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const std::uint32_t t2 = (std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22))
                                     + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            v = {t1 + t2, v[0], v[1], v[2], v[3] + t1, v[4], v[5], v[6]};
        }
        for (std::size_t i = 0; i < 8; i++) h[i] += v[i];
    }
    std::string out;
    for (const std::uint32_t word : h) {
        for (int shift = 28; shift >= 0; shift -= 4) out += "0123456789abcdef"[(word >> static_cast<unsigned>(shift)) & 0xFU];
    }
    return out;
}

}  // namespace detail

namespace {

constexpr std::size_t kMaxEntries = 4096;
constexpr std::uint64_t kMaxEntry = 64ULL << 20U;
constexpr std::uint64_t kMaxTotal = 256ULL << 20U;

std::string_view text_of(const Bytes& data) { return {reinterpret_cast<const char*>(data.data()), data.size()}; }

Bytes bytes_of(const std::string& text) {
    Bytes out(text.size());
    if (!text.empty()) std::memcpy(out.data(), text.data(), text.size());
    return out;
}

// `text` as a file name.
std::string file_stem(const std::string& text) {
    std::string out;
    // One '_' for each character that cannot stay, not for each of its bytes.
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if ((u & 0xC0U) == 0x80U) continue;
        out += u < 0x80 && (std::isalnum(u) != 0 || c == '-' || c == '_' || c == '.') ? c : '_';
    }
    out.erase(0, std::min(out.find_first_not_of('.'), out.size()));
    return out.empty() ? "_" : out;
}

// A path no other has, whatever a file system thinks of upper and lower case.
std::string unique_path(const char* folder, const std::string& stem, const std::string& ending, std::set<std::string>& taken) {
    std::string path = folder + stem + ending;
    for (int n = 2; !taken.insert(lower(path)).second; n++) path = cat(folder, stem, "-", n, ending);
    return path;
}

Files entries_of(std::span<const std::byte> archive) {
    std::vector<ZipEntry> entries;
    try {
        entries = read_zip(archive);
    } catch (const format_error& e) {
        throw format_error(std::string("damaged .omfx archive: ") + e.what());
    }
    if (entries.size() > kMaxEntries) throw format_error(cat(".omfx has more than ", kMaxEntries, " entries"));
    Files out;
    std::uint64_t total = 0;
    for (ZipEntry& e : entries) {
        try {
            check_entry_name(e.name);
        } catch (const std::invalid_argument& bad) {
            throw format_error(bad.what());
        }
        total += e.data.size();
        if (e.data.size() > kMaxEntry || total > kMaxTotal) {
            throw format_error(cat(".omfx entry '", e.name, "' is too large (limit ", kMaxEntry, " bytes per entry, ",
                                   kMaxTotal, " in all)"));
        }
        if (!out.emplace(e.name, std::move(e.data)).second) {
            throw format_error(".omfx entry '" + e.name + "' appears twice");
        }
    }
    return out;
}

void check_sprite(const EmbeddedSprite& s) {
    if (is_png(s.bytes)) {
        const auto size_at = [&](std::size_t at) {
            std::uint32_t v = 0;
            for (std::size_t i = 0; i < 4; i++) v = (v << 8U) | std::to_integer<std::uint32_t>(s.bytes[at + i]);
            return v;
        };
        if (s.bytes.size() < 24 || size_at(16) - 1 >= 0x7FFFFFFFU || size_at(20) - 1 >= 0x7FFFFFFFU) {
            throw format_error("sprite '" + s.name + "': truncated PNG header");
        }
        return;
    }
    try {
        omo::omt::read(s.bytes);
    } catch (const std::exception& e) {
        throw format_error("sprite '" + s.name + "' is neither a PNG nor an OMT: " + e.what());
    }
}

// The embedded sound files the definitions name, out of `entries`.
Files sounds_in(const std::vector<Sound>& sounds, const Files& entries) {
    Files out;
    for (const Sound& s : sounds) {
        if (!s.embedded()) continue;
        if (!is_sound_path(*s.file)) {
            refuse("sound '", s.event, "': embedded file '", *s.file, "' must be under ", kSounds);
        }
        const auto file = entries.find(*s.file);
        if (file == entries.end()) refuse("sound '", s.event, "': file '", *s.file, "' is missing from the archive");
        if (!s.checksum.value_or("").empty() && lower(*s.checksum) != sha256(file->second)) {
            refuse("sound '", s.event, "': '", *s.file, "' does not match its checksum (damaged or replaced)");
        }
        out.insert(*file);
    }
    return out;
}

// Every effect the emitters play, what sub-emitters spawn before what spawns it.
std::vector<Effect> in_order(const System& system, const std::vector<Effect>& effects) {
    std::vector<Effect> out;
    std::set<std::string> seen;
    const std::function<void(const std::string&)> add = [&](const std::string& name) {
        const auto e = std::find_if(effects.begin(), effects.end(), [&](const Effect& x) { return x.name == name; });
        if (e == effects.end() || !seen.insert(name).second) return;
        for (const SubEmitter& s : e->sub_emitters) add(s.effect);
        out.push_back(*e);
    };
    for (const Emitter& e : system.emitters) add(e.effect);
    return out;
}

// Runs `body` on system.json; what it refuses is the file's fault.
template <class F>
void in_system(F&& body) {
    try {
        body();
    } catch (const std::exception& e) {
        throw format_error(std::string(kSystem) + ": " + e.what());
    }
}

}  // namespace

bool is_archive(std::span<const std::byte> b) {
    return b.size() >= 4 && b[0] == std::byte{'P'} && b[1] == std::byte{'K'} && b[2] == std::byte{3} && b[3] == std::byte{4};
}

Document read(std::span<const std::byte> archive, const EffectCheck& check) {
    if (!is_archive(archive)) {
        throw format_error("not an .omfx v2 archive (v1 particle libraries are JSON: use OmfxMigration)");
    }
    const Files entries = entries_of(archive);
    const auto entry = [&](const char* name) -> std::string_view {
        const auto e = entries.find(name);
        if (e == entries.end()) throw format_error(cat("not an .omfx v2 document: ", name, " is missing"));
        return text_of(e->second);
    };

    const std::string_view manifest_text = entry(kManifest);
    const json::DocPtr manifest = parse(manifest_text, kManifest);
    yyjson_val* m = yyjson_doc_get_root(manifest.get());
    const auto string_member = [&](const char* key) -> std::optional<std::string> {
        yyjson_val* v = yyjson_obj_get(m, key);
        if (!yyjson_is_str(v)) return std::nullopt;
        return std::string(yyjson_get_str(v), yyjson_get_len(v));
    };
    const std::string format = string_member("format").value_or("");
    if (format != "openmason.fx") throw format_error(cat(kManifest, ": format must be 'openmason.fx', got '", format, "'"));
    yyjson_val* version = yyjson_obj_get(m, "version");
    if (!yyjson_is_int(version)) throw format_error(cat(kManifest, ": 'version' must be an integer"));
    const auto number = static_cast<std::int64_t>(yyjson_get_num(version));
    if (number > 2) throw format_error(cat(".omfx version ", number, " is newer than supported 2"));
    if (number < 2) throw format_error(cat(".omfx version ", number, " is not an archive version (v1 is JSON)"));
    const std::string id = string_member("id").value_or("");
    if (blank(id)) throw format_error(cat(kManifest, ": 'id' must be a non-blank string"));
    yyjson_val* author = yyjson_obj_get(m, "author");
    if (author != nullptr && !yyjson_is_null(author) && !yyjson_is_str(author)) {
        throw format_error(cat(kManifest, ": 'author' must be a string"));
    }

    Document out;
    out.author = string_member("author").value_or("");
    for (auto& [key, value] : raw_members(manifest_text)) {
        if (key == "extensions") {
            out.extensions = raw_members(value);
        } else if (key != "format" && key != "version" && key != "id" && key != "author" && value != "null") {
            out.foreign_fields.emplace_back(std::move(key), std::move(value));
        }
    }

    const json::DocPtr system = parse(entry(kSystem), kSystem);
    in_system([&] {
        const GraphFile graph_file = [&](const std::string& effect, const std::string& path) {
            if (!path.starts_with(kGraphs)) refuse("effect '", effect, "': graph '", path, "' must be under ", kGraphs);
            const auto file = entries.find(path);
            if (file == entries.end()) refuse("effect '", effect, "': graph '", path, "' is missing from the archive");
            const json::DocPtr graph = parse(text_of(file->second), path);
            return parse_graph(yyjson_doc_get_root(graph.get()));
        };
        SystemParts parts = parse_system(id, yyjson_doc_get_root(system.get()), graph_file, check);
        out.system = std::move(parts.system);
        out.effects = in_order(out.system, parts.effects);
        out.sounds = sounds_in(out.system.sounds, entries);
        for (const auto& [name, file] : parts.sprites) {
            const auto image = entries.find(file);
            if (image == entries.end()) refuse("sprite '", name, "': file '", file, "' is missing from the archive");
            out.sprites.push_back({name, image->second});
            check_sprite(out.sprites.back());
        }
    });
    for (const auto& [path, data] : entries) {
        if (!is_reserved(path)) out.extra.emplace(path, data);
    }
    try {
        validate(out);
    } catch (const std::invalid_argument& e) {
        throw format_error(std::string("invalid .omfx document: ") + e.what());
    }
    return out;
}

Bytes write(const Document& d) {
    try {
        validate(d);
    } catch (const std::invalid_argument& e) {
        throw format_error("cannot write " + d.system.name + ": " + e.what());
    }
    std::set<std::string> taken;
    for (const auto& [path, data] : d.extra) taken.insert(lower(path));
    std::vector<ZipEntry> files;
    std::map<std::string, std::string> graph_paths;
    for (const Effect& e : d.effects) {
        if (!e.graph) continue;
        const std::string path = unique_path(kGraphs, file_stem(e.name), ".json", taken);
        graph_paths.emplace(e.name, path);
        files.push_back({path, bytes_of(write_graph(*e.graph)), false});
    }
    std::vector<std::pair<std::string, std::string>> sprite_files;
    for (const EmbeddedSprite& s : d.sprites) {
        const std::string path = unique_path(kTextures, file_stem(s.name), is_png(s.bytes) ? ".png" : ".omt", taken);
        sprite_files.emplace_back(s.name, path);
        files.push_back({path, s.bytes, true});
    }

    jackson::Writer w(false);
    w.begin_object();
    w.field("format", "openmason.fx");
    w.field_int("version", 2);
    w.field("id", d.system.name);
    w.field("author", d.author);
    for (const auto& [key, value] : d.foreign_fields) {
        w.key(key);
        w.raw(value);
    }
    if (!d.extensions.empty()) {
        w.key("extensions");
        w.begin_object();
        for (const auto& [key, value] : d.extensions) {
            w.key(key);
            w.raw(value);
        }
        w.end_object();
    }
    w.end_object();

    std::vector<ZipEntry> entries;
    entries.push_back({kManifest, bytes_of(w.take()), false});
    entries.push_back({kSystem, bytes_of(system_text(d, graph_paths, &sprite_files)), false});
    std::move(files.begin(), files.end(), std::back_inserter(entries));
    for (const Files* group : {&d.sounds, &d.extra}) {
        for (const auto& [path, data] : *group) entries.push_back({path, data, false});
    }
    return write_zip(entries);
}

std::string system_json(const Document& d) {
    validate(d);
    return system_text(d, {}, nullptr);
}

Document with_system_json(const Document& d, std::string_view text, const EffectCheck& check) {
    const json::DocPtr doc = parse(text, kSystem);
    Document out = d;
    in_system([&] {
        // The sprites are the document's, whatever the text says about them.
        yyjson_mut_doc* copy = yyjson_doc_mut_copy(doc.get(), nullptr);
        const json::MutDocPtr edited(copy);
        yyjson_mut_obj_remove_key(yyjson_mut_doc_get_root(copy), "sprites");
        const json::DocPtr system(yyjson_mut_doc_imut_copy(copy, nullptr));
        SystemParts parts = parse_system(d.system.name, yyjson_doc_get_root(system.get()), {}, check);
        out.system = std::move(parts.system);
        out.effects = in_order(out.system, parts.effects);
        out.sounds = sounds_in(out.system.sounds, d.sounds);
    });
    try {
        validate(out);
    } catch (const std::invalid_argument& e) {
        throw format_error(std::string("invalid .omfx document: ") + e.what());
    }
    return out;
}

// ---- version 1 ----------------------------------------------------------------------------------

std::int32_t default_burst(const Effect& effect) { return effect.sub_emitters.empty() ? 60 : 1; }

namespace {

// Cuts frames out of a sprite sheet.
class AtlasCutter {
public:
    explicit AtlasCutter(const Atlas& atlas) : atlas_(atlas) {}

    Bytes cell(const std::string& effect, std::int32_t frame) {
        if (image_.pixels.empty() && !decode_image(atlas_.image, image_)) {
            throw format_error("the atlas image is not a readable image");
        }
        const int w = image_.width / atlas_.columns, h = image_.height / atlas_.rows;
        if (w < 1 || h < 1) {
            throw format_error(cat("the ", image_.width, "x", image_.height, " atlas image is smaller than its ",
                                   atlas_.columns, "x", atlas_.rows, " grid"));
        }
        if (frame < 0 || frame >= atlas_.columns * atlas_.rows) {
            throw format_error(cat("effect '", effect, "': atlas frame ", frame, " is outside the ", atlas_.columns, "x",
                                   atlas_.rows, " grid"));
        }
        const int x = (frame % atlas_.columns) * w, y = (frame / atlas_.columns) * h;
        std::vector<unsigned char> pixels;
        for (int row = 0; row < h; row++) {
            const auto from = image_.pixels.begin() + (static_cast<std::ptrdiff_t>(y + row) * image_.width + x) * 4;
            pixels.insert(pixels.end(), from, from + static_cast<std::ptrdiff_t>(w) * 4);
        }
        return import::detail::encode_png(pixels.data(), w, h, 4);
    }

private:
    const Atlas& atlas_;
    RgbaImage image_;
};

// Rewrites an effect from before #97 to sprites of its own, or to the soft disc without the sheet.
void leave_atlas(yyjson_mut_doc* doc, yyjson_mut_val* e, const Atlas* atlas, AtlasCutter* cutter, Files& cells,
                 std::vector<std::string>& warnings) {
    const char* sprite = yyjson_mut_get_str(yyjson_mut_obj_get(e, "sprite"));
    if (sprite == nullptr || lower(trimmed(sprite)) != "atlas") return;
    const char* given = yyjson_mut_get_str(yyjson_mut_obj_get(e, "name"));
    const std::string name = given != nullptr ? given : "?";
    yyjson_mut_val* frames = yyjson_mut_obj_get(e, "frames");
    const auto number = [&](const char* key, std::int32_t fallback) {
        yyjson_mut_val* v = yyjson_mut_obj_get(frames, key);
        return yyjson_mut_is_num(v) ? static_cast<std::int32_t>(yyjson_mut_get_num(v)) : fallback;
    };
    const std::int32_t start = number("start", 0), count = std::max(1, number("count", 1));
    const bool animate = yyjson_mut_get_bool(yyjson_mut_obj_get(frames, "animate"));
    if (static_cast<std::size_t>(count) > kMaxTextures) {
        throw format_error(cat("effect '", name, "': ", count, " atlas frames, at most ", kMaxTextures, " sprites per effect"));
    }
    for (const char* key : {"frames", "sprite", "textures", "animate"}) yyjson_mut_obj_remove_key(e, key);
    if (atlas == nullptr) {
        yyjson_mut_obj_add_str(doc, e, "sprite", "soft_disc");
        warnings.push_back(cat("effect '", name, "': atlas frames ", start, "..", start + count - 1,
                               " dropped (no atlas image given); it now uses the soft disc"));
        return;
    }
    yyjson_mut_val* textures = yyjson_mut_obj_add_arr(doc, e, "textures");
    for (std::int32_t f = start; f < start + count; f++) {
        const std::string cell = cat("atlas-", f);
        if (!cells.contains(cell)) cells.emplace(cell, cutter->cell(name, f));
        yyjson_mut_arr_add_strcpy(doc, textures, cell.c_str());
    }
    yyjson_mut_obj_add_str(doc, e, "sprite", "texture");
    yyjson_mut_obj_add_bool(doc, e, "animate", animate);
}

}  // namespace

Migration migrate(std::string_view text, const MigrationOptions& options, const EffectCheck& check) {
    Migration out;
    const json::DocPtr source = parse_library(text);
    const json::MutDocPtr doc(yyjson_doc_mut_copy(source.get(), nullptr));
    const Atlas* atlas = options.atlas ? &*options.atlas : nullptr;
    std::optional<AtlasCutter> cutter;
    if (atlas != nullptr) cutter.emplace(*atlas);
    Files cells;
    std::size_t i = 0, n = 0;
    yyjson_mut_val* e = nullptr;
    yyjson_mut_arr_foreach(yyjson_mut_obj_get(yyjson_mut_doc_get_root(doc.get()), "effects"), i, n, e) {
        if (yyjson_mut_is_obj(e)) leave_atlas(doc.get(), e, atlas, cutter ? &*cutter : nullptr, cells, out.warnings);
    }
    std::size_t length = 0;
    const json::CharPtr rewritten(yyjson_mut_write(doc.get(), YYJSON_WRITE_NOFLAG, &length));
    const std::vector<Effect> effects = read_effects({rewritten.get(), length}, {}, check);

    std::map<std::string, std::optional<EmbeddedSprite>> sprites;
    std::vector<std::string> missing;
    const auto sprite = [&](const std::string& name) -> const std::optional<EmbeddedSprite>& {
        const auto [at, fresh] = sprites.try_emplace(name);
        if (!fresh) return at->second;
        Image image;
        if (const auto cell = cells.find(name); cell != cells.end()) {
            image = {Image::State::found, cell->second, {}};
        } else if (options.sprites) {
            image = options.sprites(name);
        }
        if (image.state == Image::State::missing) {
            missing.push_back(name);
            return at->second;
        }
        if (image.state == Image::State::found) {
            EmbeddedSprite made{name, std::move(image.bytes)};
            try {
                check_sprite(made);
                at->second = std::move(made);
                return at->second;
            } catch (const std::exception& bad) {
                image.why = bad.what();
            }
        }
        out.warnings.push_back("texture '" + name + "' could not be embedded (" + image.why
                               + "); it stays a name for the host to resolve");
        return at->second;
    };
    for (const Effect& effect : effects) {
        Document d;
        d.author = options.author;
        d.system = single(effect, std::max(0, options.burst ? options.burst(effect) : default_burst(effect)));
        d.effects = in_order(d.system, effects);
        std::set<std::string> used;
        for (const Effect& played : d.effects) {
            for (const std::string& name : played.textures) {
                if (!used.insert(name).second) continue;
                if (const auto& found = sprite(name)) d.sprites.push_back(*found);
            }
        }
        try {
            validate(d);
        } catch (const std::invalid_argument& bad) {
            throw format_error("cannot migrate effect '" + effect.name + "': " + bad.what());
        }
        out.documents.push_back(std::move(d));
    }
    for (const std::string& name : missing) {
        out.warnings.push_back("texture '" + name + "' was not found; it stays a name for the host to resolve");
    }
    return out;
}

// ---- images -------------------------------------------------------------------------------------

bool is_png(std::span<const std::byte> b) {
    static constexpr unsigned char kSignature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    return b.size() >= sizeof kSignature && std::memcmp(b.data(), kSignature, sizeof kSignature) == 0;
}

RgbaImage decode_sprite(const EmbeddedSprite& sprite) {
    RgbaImage out;
    if (is_png(sprite.bytes)) {
        if (!decode_image(sprite.bytes, out)) throw format_error("sprite '" + sprite.name + "': not a readable image");
        return out;
    }
    const omo::omt::Texture texture = omo::omt::read(sprite.bytes);
    for (const omo::omt::Layer& layer : texture.layers) {
        RgbaImage image;
        if (!layer.visible || layer.png.empty() || !decode_image(layer.png, image)) continue;
        if (image.width != texture.width || image.height != texture.height) continue;
        if (out.pixels.empty()) out = {image.width, image.height, std::vector<unsigned char>(image.pixels.size())};
        blend_over(out.pixels, image.pixels, layer.opacity);
    }
    if (out.pixels.empty()) throw format_error("sprite '" + sprite.name + "': the OMT has no visible pixels");
    return out;
}

}  // namespace cenda::omformat::omfx
