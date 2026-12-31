// A game's asset containers (mct_* and omformat/container.hpp, OpenMason #222): what is read of them, and what a save keeps.
//
// fixtures/container: cases.json has small files, entry by entry; answers.txt what the game's Java parsers said about each on 2026-12-30,
// before they went. The descriptions are those of the game's plugin (fixtures/editor/plugins/stonebreak).

#include "mason/container.h"

#include "omformat/container.hpp"
#include "omformat/omo.hpp"
#include "mason/sha256.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace container = cenda::omformat::container;
using cenda::omformat::parse_json;
using cenda::omformat::Value;
using cenda::omformat::ZipEntry;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

void same(const std::string& what, const std::string& is, const std::string& wanted) {
    if (is == wanted) return;
    std::fprintf(stderr, "%s\n--- is\n%s\n--- wanted\n%s\n", what.c_str(), is.c_str(), wanted.c_str());
    ++failures;
}

std::string read_file(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    std::string out{std::istreambuf_iterator<char>(in), {}};
    std::erase(out, '\r');
    return out;
}

std::span<const std::byte> bytes_of(const std::string& s) { return std::as_bytes(std::span(s)); }

std::string zip_of(const Value& entries) {
    std::vector<ZipEntry> all;
    for (const auto& [name, content] : *entries.object()) {
        const auto bytes = bytes_of(*content.string());
        all.push_back({name, {bytes.begin(), bytes.end()}, false});
    }
    const std::vector<std::byte> out = cenda::omformat::write_zip(all);
    return {reinterpret_cast<const char*>(out.data()), out.size()};
}

struct Destroy {
    void operator()(mct_format* f) const { mct_format_destroy(f); }
    void operator()(mct_file* f) const { mct_close(f); }
};
using Format = std::unique_ptr<mct_format, Destroy>;
using File = std::unique_ptr<mct_file, Destroy>;

struct Game {
    std::map<std::string, Value> described;  // by file type
    std::map<std::string, Format> formats;

    Game() {
        const Value plugin = parse_json(read_file(MASON_EDITOR_FIXTURES "/plugins/stonebreak/plugin.json")).value();
        for (const Value& c : *plugin.at_pointer("/contributes/assetContainers").array()) {
            const std::string type = c["fileType"].as_string();
            described[type] = c;
            formats[type].reset(mct_format_read(cenda::omformat::write_json(c).c_str()));
            CHECK(formats[type] != nullptr);
        }
    }
    File open(const std::string& type, const std::string& file, const std::string& name) const {
        // The game's Java took entities only whole, and objects with a warning.
        return File(mct_open(formats.at(type).get(), reinterpret_cast<const uint8_t*>(file.data()), static_cast<int64_t>(file.size()), name.c_str(), type == "sbe" ? MCT_STRICT : 0));
    }
};

// ---- what a file says, as the recording has it ----

std::string sum(const uint8_t* data, int64_t size) {
    if (data == nullptr) return "-";
    uint32_t crc = 0xffffffffU;
    for (int64_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1U) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    char text[40];
    std::snprintf(text, sizeof text, "%lld:%08x", static_cast<long long>(size), ~crc);
    return text;
}
std::string number(float v) { return cenda::omformat::omo::java_float(v); }
std::string or_dash(const char* s) { return s != nullptr ? s : "-"; }
std::string flag(bool b) { return b ? "true" : "false"; }

std::string describe(const Value& c, const mct_file* file) {
    mct_info info{};
    CHECK(mct_get(file, &info) == 0);
    const char* const whole = mct_json(file, "");
    const Value manifest = parse_json(whole != nullptr ? whole : "null").value();
    std::string out = "texts";
    std::set<std::string> known{"extensions", "checksumAlgorithm"};
    for (const auto& [key, field] : *c["fields"].object()) known.insert(key);
    const auto key_of = [&](std::string_view word) { return container::key_of(*c["fields"].object(), word); };
    const auto text = [&](const std::string& key) { out += "|" + container::text_at(manifest, key).value_or("-"); };
    text("version");
    for (const char* word : {"$id", "$name"}) text(key_of(word));
    text(c["fileType"] == Value("sbe") ? "entityType" : key_of("$type"));
    for (const char* word : {"$pack", "$checksum", "$author", "$description", "$created"}) text(key_of(word));
    CHECK(or_dash(info.id) == container::text_at(manifest, key_of("$id")).value_or("-") && or_dash(info.name) == container::text_at(manifest, key_of("$name")).value_or("-"));
    CHECK(or_dash(info.type) == container::text_at(manifest, key_of("$type")).value_or("-"));

    out += std::string("\nabout ") + (info.is_model != 0 ? "model " : "texture ") + sum(info.content, info.content_size) + " mesh " + sum(info.mesh, info.mesh_size) + "\n";
    for (int32_t i = 0; i < info.states; ++i) {
        mct_state s{};
        CHECK(mct_state_get(file, i, &s) == 0);
        out += "state " + or_dash(s.name) + (i == info.default_state ? "* " : " ") + sum(s.content, s.content_size) + " mesh " + sum(s.mesh, s.mesh_size);
        if (s.clip != nullptr) {
            std::string parts;
            const Value& moved = manifest.at_pointer("/states/" + std::to_string(i) + "/animation/requiredParts");
            for (const std::string& part : container::ids_in(moved, "")) parts += (parts.empty() ? "" : ",") + part;
            out += " clip=" + or_dash(s.clip_name) + "|" + number(s.clip_seconds) + "|" + number(s.clip_fps) + "|" + flag(s.clip_loops != 0) + "|" + parts + "|" + sum(s.clip, s.clip_size);
        }
        out += "\n";
    }
    for (int32_t i = 0; i < info.variants; ++i) {
        mct_variant v{};
        CHECK(mct_variant_get(file, i, &v) == 0);
        out += "variant " + or_dash(v.name) + " " + sum(v.model, v.model_size) + "\n";
    }
    if (info.character != nullptr) out += "character " + sum(info.character, info.character_size) + "\n";
    for (int32_t i = 0; i < info.sounds; ++i) {
        mct_sound s{};
        CHECK(mct_sound_get(file, i, &s) == 0);
        out += "sound " + or_dash(s.event) + "|" + or_dash(s.entry) + "|" + or_dash(s.checksum) +
               "|" + or_dash(s.resource) + "|" + number(s.volume) + "|" + number(s.pitch_min) + "|" + number(s.pitch_max) + "|" + flag(s.variation != 0) + "|" + sum(s.sample, s.sample_size) + "\n";
    }
    for (int32_t i = 0; i < info.fx; ++i) {
        mct_fx f{};
        CHECK(mct_fx_get(file, i, &f) == 0);
        out += "fx " + or_dash(f.event) + "|" + or_dash(f.fx) + "|" + number(f.offset[0]) + "|" + number(f.offset[1]) + "|" + number(f.offset[2]) + "|" + flag(f.tint != 0);
        for (int32_t p = 0; p < f.parameters; ++p) {
            mct_fx_parameter value{};
            CHECK(mct_fx_parameter_get(file, i, p, &value) == 0);
            out += "|" + or_dash(value.name) + "=[";
            for (int32_t k = 0; k < value.components; ++k) out += (k > 0 ? ", " : "") + number(value.value[k]);
            out += "]";
        }
        out += "\n";
    }
    if (const auto* all = manifest["extensions"].object()) {
        for (const auto& [key, v] : *all) out += "extension " + key + " " + cenda::omformat::write_json(v) + "\n";
    }
    for (const auto& [key, v] : *manifest.object()) {
        if (!known.contains(key) && !v.is_null()) out += "field " + key + " " + cenda::omformat::write_json(v) + "\n";
    }
    return out;
}

// The recording has older fields where they stood; the engine gathers them. JSON is laid out as the engine does.
std::string gathered(const Value& c, const std::vector<std::string>& lines) {
    std::string out, fields;
    std::vector<std::pair<std::string, Value>> extensions;
    std::map<std::string, Value> older;
    const std::string into = c["gather"].object() != nullptr ? c["gather"]["into"].as_string().substr(std::string("/extensions/").size()) : "";
    for (const std::string& line : lines) {
        const bool extension = line.starts_with("extension "), field = line.starts_with("field ");
        if (!extension && !field) {
            out += line + "\n";
            continue;
        }
        const std::size_t from = line.find(' ') + 1, to = line.find(' ', from);
        const std::string key = line.substr(from, to - from);
        const Value v = parse_json(line.substr(to + 1)).value();
        const Value* moves = c["gather"].find("fields");
        const bool old = field && moves != nullptr && std::ranges::find(*moves->array(), Value(key)) != moves->array()->end();
        if (extension) extensions.emplace_back(key, v);
        else if (old) older[key] = v;
        else fields += line.substr(0, to + 1) + cenda::omformat::write_json(v) + "\n";
    }
    const bool there = std::ranges::find(extensions, into, [](const auto& e) { return e.first; }) != extensions.end();
    if (!older.empty() && !there) {
        Value v;
        for (const Value& key : *c["gather"]["fields"].array()) {
            if (const auto found = older.find(key.as_string()); found != older.end()) v.set(found->first, found->second);
        }
        extensions.emplace_back(into, v);
    }
    for (const auto& [key, v] : extensions) out += "extension " + key + " " + cenda::omformat::write_json(v) + "\n";
    return out + fields;
}

std::map<std::string, std::vector<std::string>> recorded() {
    std::map<std::string, std::vector<std::string>> out;
    std::vector<std::string>* at = nullptr;
    const std::string text = read_file(MASON_CONTAINER_FIXTURES "/answers.txt");
    for (std::size_t from = 0; from < text.size();) {
        const std::size_t end = std::min(text.find('\n', from), text.size());
        const std::string line = text.substr(from, end - from);
        if (line.starts_with("== ")) at = &out[line.substr(3)];
        else at->push_back(line);
        from = end + 1;
    }
    return out;
}

// Where the engine is stricter than the game's Java was: the editor always was.
const std::set<std::string> kRefusedNow = {
    "without_author.sbt",  // each of the texts must be there, as for the other two
};

void every_case_says_what_it_said(const Game& game) {
    const Value cases = parse_json(read_file(MASON_CONTAINER_FIXTURES "/cases.json")).value();
    const auto answers = recorded();
    CHECK(cases.object()->size() == answers.size() && answers.size() > 50);
    for (const auto& [name, entries] : *cases.object()) {
        const std::string type = name.substr(name.rfind('.') + 1);
        const File file = game.open(type, zip_of(entries), name);
        const std::vector<std::string>& answer = answers.at(name);
        const bool refused = answer.front().starts_with("refused ") || kRefusedNow.contains(name);
        if (refused != (file == nullptr)) {
            std::fprintf(stderr, "%s: %s\n", name.c_str(), file == nullptr ? mct_last_error() : "was refused");
            ++failures;
        } else if (!refused) {
            same(name, describe(game.described.at(type), file.get()), gathered(game.described.at(type), answer));
        }
    }
}

void what_is_wrong_is_noted(const Game& game) {
    const Value cases = parse_json(read_file(MASON_CONTAINER_FIXTURES "/cases.json")).value();
    const auto notes = [&](const char* name) {
        const File file = game.open("sbo", zip_of(cases[name]), name);
        mct_info info{};
        CHECK(mct_get(file.get(), &info) == 0);
        return std::string(info.notes != nullptr ? info.notes : "");
    };
    CHECK(notes("picture.sbo").empty() && notes("upper_checksum.sbo").empty());
    CHECK(notes("wrong_checksum.sbo").starts_with("Checksum mismatch for texture.omt: expected abc got 2cea27") && notes("wrong_checksum.sbo").ends_with(" in SBO: wrong_checksum.sbo"));
    const std::string sounds = notes("sounds.sbo");
    CHECK(std::ranges::count(sounds, '\n') == 6 && sounds.contains("sound event cannot be blank") && sounds.contains("volume must be > 0, got 0.0"));
}

void nothing_is_no_file(const Game& game) {
    mct_info info{};
    CHECK(mct_format_read(nullptr) == nullptr && mct_open(nullptr, nullptr, 0, nullptr, 0) == nullptr && mct_get(nullptr, &info) == -1);
    CHECK(game.open("sbo", "no zip", "x.sbo") == nullptr && std::string(mct_last_error()).contains("zip"));
    const Value cases = parse_json(read_file(MASON_CONTAINER_FIXTURES "/cases.json")).value();
    const File file = game.open("sbe", zip_of(cases["cow.sbe"]), "cow.sbe");
    mct_state s{};
    mct_fx_parameter p{};
    CHECK(mct_state_get(file.get(), 3, &s) == -1 && mct_state_get(file.get(), -1, &s) == -1 && mct_fx_parameter_get(file.get(), 0, 0, &p) == -1);
    CHECK(mct_json(file.get(), "/nothing/there") == nullptr && std::string(mct_json(file.get(), "/herd/size")) == "4");
}

void a_description_has_rules() {
    const auto refusal = [](const char* json) { return mct_format_read(json) == nullptr ? std::string(mct_last_error()) : "(taken)"; };
    CHECK(refusal("{") != "(taken)" && refusal("[]") == "asset container must be an object");
    CHECK(refusal(R"({"name": "X", "model": "m", "fields": {"a": "$idd"}})") == "asset container/fields/a: nothing is called $idd");
    CHECK(refusal(R"({"name": "X", "fields": {"a": "$id"}})") == "asset container/model or texture is missing");
    CHECK(refusal(R"({"name": "X", "model": "m", "fields": {"a": "$id"}, "states": {"folder": "s", "fields": {"n": "$name"}}})") == "asset container/states/folder must end with a slash");
    CHECK(refusal(R"({"name": "X", "model": "m", "fields": {"a": "$id"}, "states": {"folder": "s/", "clipp": "c", "fields": {"n": "$name"}}})") == "asset container/states has an unknown field clipp");
}

// What nobody described comes through a save as it was, to the byte.
void a_save_keeps_what_it_does_not_know(const Game& game) {
    const container::Description d = container::read_description(game.described.at("sbo"), "sbo");
    const std::string odd = R"({"z": 12345678901234567890,  "a":[1.50 , 1e3]})", manifest = R"({"version": "1.13", "objectId": "x:a", "objectName": "A", "objectType": "item", "objectPack": "p",
        "checksum": "", "author": "me", "createdAt": "2026-01-01T00:00:00Z", "textureFile": "texture.omt", "mine": )" + odd + R"(, "extensions": {"other:thing": )" + odd + "}}";
    const std::string file = zip_of(cenda::omformat::Object{{"manifest.json", manifest}, {"texture.omt", "picture"}, {"notes/read me.txt", std::string("\0\r\n", 3)}});
    container::Contents c = container::read(d, bytes_of(file), "a.sbo");
    c.author = "somebody else";
    const auto written = cenda::omformat::read_zip_texts(bytes_of(container::write(d, c)));
    CHECK(written.size() == 3 && written[2].first == "notes/read me.txt" && written[2].second == std::string("\0\r\n", 3));
    CHECK(written[0].second.contains("\"mine\" : " + odd) && written[0].second.contains("\"other:thing\" : " + odd) && written[0].second.contains("somebody else"));
}

void digests() {
    CHECK(container::sha256("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(container::sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(container::sha256(std::string(1'000'000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

    // The processor's instructions, where it has them, against the plain way.
    std::string bytes(64 * 9, '\0');
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<char>(i * 31 + i / 7);
    const auto* const data = reinterpret_cast<const unsigned char*>(bytes.data());
    std::array<std::uint32_t, 8> fast{1, 2, 3, 4, 5, 6, 7, 0x89abcdef}, plain = fast;
    mason::sha256_detail::blocks(fast, data, 9);
    for (std::size_t i = 0; i < 9; ++i) mason::sha256_detail::block(plain, data + i * 64);
    CHECK(fast == plain);
}

}  // namespace

int main() {
    CHECK(mct_abi_version() == MCT_ABI_VERSION);
    const Game game;
    every_case_says_what_it_said(game);
    what_is_wrong_is_noted(game);
    nothing_is_no_file(game);
    a_description_has_rules();
    a_save_keeps_what_it_does_not_know(game);
    digests();
    if (failures > 0) std::fprintf(stderr, "%d failures\n", failures);
    return failures > 0 ? 1 : 0;
}
