// A game's own files for objects, textures and entities, described as data (OpenMason #211, #222): a zip of a JSON manifest and
// the models, textures, clips and sounds it names. docs/plugins.md, "Asset containers", says what a description may say; one reader
// and one writer serve every game, the editor and the running game alike.
#pragma once

#include "omformat/value.hpp"
#include "omformat/zip_archive.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cenda::omformat::container {

// ---- what a game says of its files ----

struct Description {
    std::string name;             // "SBO": in messages
    std::string manifest = "manifest.json";
    std::string model, texture;   // entries for what it is about, an .omo or an .omt; with both described a file has one of them
    std::string mesh;             // of a texture: the entry with the model made of its picture; "" = none
    std::string character;        // the entry for a character definition; "" = none
    std::string sounds;           // the folder of its embedded sounds; "" = none

    // Its fields in their order. A text that begins with '$' is one of the words below, with '?' at its end left out when there is
    // nothing (else it is null); {"keep": x} is whatever stands there, x at first; anything else always says the same.
    using Fields = std::vector<std::pair<std::string, Value>>;
    Fields fields;
    static constexpr std::string_view kWords[] = {"$id", "$name", "$type", "$pack", "$author", "$description", "$created", "$checksum", "$model",
                                                  "$texture", "$mesh", "$meshChecksum", "$states", "$defaultState", "$variants", "$sounds", "$fx", "$character"};
    struct Rows {
        std::string folder;  // "states/": each has one below it, by its name
        std::string model, texture, mesh, clip;  // the names of its entries there
        Fields fields;       // of an element, with words of its own
        bool choose_loop = false;  // whether a clip repeats is said here; else the clip says it
        bool there() const { return !fields.empty(); }
        // "$file": each has what it is about for itself, and the default one's is the container's. Else "$model": it may replace the model.
        bool own() const;
    };
    static constexpr std::string_view kRowWords[] = {"$name", "$file", "$isModel", "$checksum", "$mesh", "$meshChecksum", "$model", "$clip"};
    Rows states, variants;

    // Fields that older files have at the top: read as if they were in this object, and moved into it with an edit, in this order.
    std::string gather_into;            // a pointer: "/extensions/mygame:data"
    std::vector<std::string> gathered;

    struct Type {
        std::string id, title;
        bool needs_model = false;
    };
    std::vector<Type> types;     // what "$type" can be; empty = it has none

    // The fields of a description's JSON object that read_description takes; the others are the editor's.
    static constexpr std::string_view kFields[] = {"name", "manifest", "model", "texture", "mesh", "character", "sounds", "fields", "states", "variants",
                                                   "gather", "types", "needModel"};
};

// `where` begins the messages. Throws std::invalid_argument.
Description read_description(const Value& json, const std::string& where);

// A field that is filled in: "$fx?" is {"$fx", true}. word is "" for one that says something itself.
struct Word {
    std::string_view word;
    bool optional = false;
};
Word word_of(const Value& field);
// The name of the field a word fills; "" = there is none.
std::string key_of(const Description::Fields& fields, std::string_view word);

// ---- what is in one ----

using Blob = std::shared_ptr<const std::string>;  // the content of an entry; null = there is none
inline Blob blob(std::string content) { return std::make_shared<const std::string>(std::move(content)); }

inline constexpr const char* kOriginal = "(original)";

// An .omo, .omt, .omanim or sound that lies in the container, and what it is called: kOriginal, or the file it was picked from.
struct Part {
    Blob bytes;
    std::string label;
    explicit operator bool() const { return bytes != nullptr; }
    friend bool operator==(const Part&, const Part&) = default;
};

enum class Loop { clip, loop, once };  // "Clip default", "Loop", "Play once"

struct State {
    std::string name;
    Part content;  // what it is about for itself, or a model instead of the container's
    Part clip;
    Loop loop = Loop::clip;
    bool clip_loops = true;  // what the clip says itself
    Blob mesh;               // made of its picture
    Value extra = {};             // fields of it nobody described; so below
    bool loops() const { return loop == Loop::clip ? clip_loops : loop == Loop::loop; }
    friend bool operator==(const State&, const State&) = default;
};
struct Variant {
    std::string name;
    Part model;
    Value extra = {};
    friend bool operator==(const Variant&, const Variant&) = default;
};
struct Sound {
    std::string event, resource;  // resource: "/sounds/x.wav" of the game, while it is not embedded
    bool embedded = false;
    Part sample;
    std::string extension = "wav";
    float volume = 1;
    bool variation = true;
    float pitch_min = 0.9f, pitch_max = 1.1f;
    Value extra = {};
    friend bool operator==(const Sound&, const Sound&) = default;
};
struct FxBinding {
    struct Param {
        std::string name;
        int components = 1;  // 1, 3, 4
        std::array<float, 4> values{};
        friend bool operator==(const Param&, const Param&) = default;
    };
    std::string event, fx;
    std::array<float, 3> offset{};
    bool tint = false;
    std::vector<Param> params;
    Value extra = {};
    friend bool operator==(const FxBinding&, const FxBinding&) = default;
};

// Everything a save writes. Copies are cheap: what is large is shared and never changes.
struct Contents {
    std::string id, name, type, pack, author, description, created;
    bool model = true;     // it is about an .omo, else an .omt
    Part content;          // that; while there is a default state of its own content, that one's counts
    Blob mesh;             // made of its picture
    std::vector<State> states;
    int default_state = 0;
    std::vector<Variant> variants;
    std::vector<Sound> sounds;
    std::vector<FxBinding> fx;
    Array odd_sounds, odd_fx;  // that cannot be read, and so not be shown: they stay, behind the others
    Part character;

    // The manifest as it was read, what older files have elsewhere gathered. Fields the above stands for are written from there.
    Value manifest = Object{};
    Blob manifest_text;             // word for word: what nobody changes is written as it was
    std::vector<ZipEntry> others;   // entries nobody knows

    // The .omo or .omt a save writes as the container's.
    const Blob& main(const Description& c) const {
        return c.states.there() && c.states.own() && !states.empty() ? states[static_cast<std::size_t>(default_state)].content.bytes : content.bytes;
    }
};

// ---- files ----

enum class Check {
    none,    // what is named and missing is left out where that can be mended, and checksums are not looked at: for an editor
    note,    // a checksum that is wrong is a note
    refuse,  // so are they, and whatever is named must be there
};

// `file` is what messages call it. notes, one line each: what was left out or is not as it says. Throws std::runtime_error.
Contents read(const Description& c, std::span<const std::byte> archive, const std::string& file, Check check = Check::none, std::vector<std::string>* notes = nullptr);
// Throws std::runtime_error. Fields and entries nobody knows are in it as they were read.
std::string write(const Description& c, const Contents& s);
std::string write_manifest(const Description& c, const Contents& s);  // that entry of it
// What its sounds are called in there, "" for one that is not embedded. They are named anew each time, by what they are for: "sounds/step_0.wav".
std::vector<std::string> sound_entries(const Description& c, const Contents& s);
// FX bindings as a manifest has them. What cannot be read goes to `odd`, and why to the notes.
std::vector<FxBinding> read_fx_bindings(const Value& list, Array* odd = nullptr, std::vector<std::string>* notes = nullptr);

// ---- a manifest's fields, read as Jackson hands them to a Java parser: a number is a text too, "true" is true ----

const Value* given(const Value& object, std::string_view key);  // a field that is there and not null
std::string text_of(const Value& v);  // asText
double number_of(const Value& v);     // asDouble
bool flag_of(const Value& v);         // asBoolean
std::optional<std::string> text_at(const Value& object, std::string_view key);  // none where nothing is given

// The manifest.json of a zip in memory; null when there is none. Throws std::runtime_error.
Value manifest_in(const std::string& zip);

// What an animation clip says about itself.
struct ClipInfo {
    std::optional<std::string> name;
    float fps = 30, duration = 1;
    bool loop = true, says_loop = false;  // whether it says so itself
    std::vector<std::string> parts;  // it moves
};
ClipInfo clip_info(const std::string& omanim);  // the usual values where it cannot be read
std::vector<std::string> ids_in(const Value& list, std::string_view key);  // of a list of texts (""), or of objects

// "/a/b" of a manifest: the object that holds the last name, made when there is none; and that name.
Value& holder_of(Value& manifest, std::string_view pointer, std::string* last);

std::string instant_now();  // as java.time.Instant prints it: with 0, 3, 6 or 9 digits of a second
std::string sha256(const std::string& bytes);  // lower-case hex
std::string trimmed(std::string_view text);  // as Java's String.trim
std::string shown(float v);              // a float as Java's JSON writer puts it
double as_written(float v);              // the number that reads the same again: 0.1f -> 0.1

}  // namespace cenda::omformat::container
