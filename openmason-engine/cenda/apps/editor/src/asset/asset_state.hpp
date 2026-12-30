// What an asset container holds while it is edited (OpenMason #211): everything a save writes, read once. Copies are cheap: what is large
// is shared and never changes.
#pragma once

#include "omformat/zip_archive.hpp"
#include "plugin/contributions.hpp"

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mason::editor::asset {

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

struct AssetState {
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
    std::map<std::string, Value> forms;  // what is in the form of each section, by its id (Forms::load)
    Blob manifest_text;                             // word for word: what nobody changes is written as it was
    std::vector<cenda::omformat::ZipEntry> others;  // entries nobody knows
    int opened = 0;  // another number for each file that was opened (Forms::load), so that a script can tell what it remembers about one

    // The .omo or .omt a save writes as the container's.
    const Blob& main(const AssetContainer& c) const {
        return c.states.there() && c.states.own() && !states.empty() ? states[static_cast<std::size_t>(default_state)].content.bytes : content.bytes;
    }
};

// Why it cannot be saved, and the tab where that is mended.
struct Problem {
    static constexpr const char *kMetadata = "core.metadata", *kStates = "core.states", *kVariants = "core.variants", *kSounds = "core.sounds", *kFx = "core.fx",
                                *kCharacter = "core.character";
    std::string tab;  // one of these, or a section's id
    std::string text;
};

}  // namespace mason::editor::asset
