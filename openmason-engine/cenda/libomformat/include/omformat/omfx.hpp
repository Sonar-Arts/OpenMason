// .omfx: FX systems - what particles do, look like and set off (OpenMason #101, native since #200).
//
// VERSION 2 is a zip archive:
//   manifest.json   {format "openmason.fx", version 2, id, author, <foreign fields>, extensions {"ns:name": ...}}
//   system.json     effects, emitters (the timeline), parameters, bindings, events, light, sounds, cues, sprites
//   graphs/*.json   the graph ("openmason.fxgraph" 1) of each effect that has modules of its own
//   textures/*      embedded sprites, PNG or OMT
//   sounds/*        embedded samples of the sound definitions
//   anything else   the game's, written back unchanged
// VERSION 1 is JSON: a library of effects ("openmason.particles" 1), which migrate() turns into documents.
//
// Reading is strict: what is wrong, and where, is the format_error's message. Extensions and foreign manifest fields keep
// their exact text. Writing is deterministic. Effects are stored once, by name; emitters and sub-emitters name them.
//
// Units: blocks, seconds, degrees; colours 0xRRGGBBAA, straight alpha.
#pragma once

#include "omformat/image.hpp"
#include "omformat/zip_archive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cenda::omformat::omfx {

using Bytes = std::vector<std::byte>;
using Files = std::map<std::string, Bytes>;  // by path, in path order

// ---- the graph of an effect ----------------------------------------------------------------------

enum class ValueType : std::int32_t { scalar, vec3 };
enum class Stage : std::int32_t { emitter_spawn, emitter_update, particle_spawn, particle_update, event, render };
inline constexpr int kStages = 6;

// Elementwise arithmetic; a scalar operand counts for all three parts of a vector.
enum class Op : std::int32_t {
    constant, read, dt, wind, random,  // sources
    write,
    add, sub, mul, div, min, max, neg, abs, sqrt, sin, cos, exp, floor, lerp, clamp,
    vec3, x, y, z, dot, cross, length, normalize,
    curve,           // values = t0, v0, t1, v1, ... held at both ends
    noise, curl,
    collide, trail   // what only built-in modules use
};
inline constexpr int kOps = 34;
int arity(Op op);

int width(ValueType type);  // 1 or 3

// A particle attribute of the graph's own; new particles start at `initial`.
struct Attribute {
    std::string name;
    ValueType type = ValueType::scalar;
    std::vector<float> initial;
    bool operator==(const Attribute&) const = default;
};

struct Node {
    std::string id;
    Op op = Op::constant;
    std::vector<std::string> inputs;  // earlier nodes of the module
    std::vector<float> values;        // constant, curve
    std::optional<std::string> attribute;  // read, write
    bool operator==(const Node&) const = default;
};

// A built-in module (named, without nodes: it is made from the effect's fields) or one of the graph's own.
struct Module {
    std::string name;
    std::optional<std::string> builtin;
    std::vector<Node> nodes;
    bool operator==(const Module&) const = default;
};

struct StageStack {
    Stage stage = Stage::particle_update;
    std::vector<Module> modules;
    bool operator==(const StageStack&) const = default;
};

inline constexpr int kGraphVersion = 1;

struct Graph {
    std::int32_t version = kGraphVersion;
    std::vector<Attribute> attributes;
    std::vector<StageStack> stages;  // a stage it leaves out runs default_stack
    bool operator==(const Graph&) const = default;
};

std::vector<Module> default_stack(Stage stage);

// ---- effects -------------------------------------------------------------------------------------

enum class Shape : std::int32_t { point, sphere, box, disc };
enum class Sprite : std::int32_t { soft_disc, square, texture };
enum class Orientation : std::int32_t { camera, velocity, axis_y, flat };
enum class Priority : std::int32_t { ambient, normal, critical };
enum class Trigger : std::int32_t { birth, death, collision, trail };
enum class Simulation : std::int32_t { cpu, gpu };

inline constexpr std::size_t kMaxTextures = 256;
inline constexpr std::size_t kMaxKeys = 8;
inline constexpr std::size_t kMaxSubEmitters = 4;

struct Range {
    float min = 0.F;
    float max = 0.F;
    [[nodiscard]] float span() const { return max - min; }
    bool operator==(const Range&) const = default;
};

struct SizeKey {
    float t = 0.F;
    float scale = 1.F;
    bool operator==(const SizeKey&) const = default;
};

struct ColorKey {
    float t = 0.F;
    std::uint32_t rgba = 0xFFFFFFFFU;
    bool operator==(const ColorKey&) const = default;
};

struct SubEmitter {
    std::string effect;
    Trigger trigger = Trigger::death;
    std::int32_t count = 1;
    float rate = 0.F;     // trail: per second
    float inherit = 0.F;  // how much of the parent's velocity
    bool operator==(const SubEmitter&) const = default;
};

struct Effect {
    std::string name;
    Range lifetime{1.F, 1.F};
    float rate = 10.F;
    Shape shape = Shape::point;
    float radius = 0.F;
    std::array<float, 3> half{};
    Range speed{1.F, 1.F};
    std::array<float, 3> direction{0.F, 1.F, 0.F};
    float spread = 15.F;
    std::array<float, 3> gravity{};
    float drag = 0.F;
    float wind = 0.F;
    Range start_size{0.25F, 0.25F};
    Range end_size{0.25F, 0.25F};
    std::vector<SizeKey> size_keys;
    std::uint32_t color_start = 0xFFFFFFFFU;
    std::uint32_t color_end = 0xFFFFFFFFU;
    std::vector<ColorKey> color_keys;
    float color_jitter = 0.F;
    float fade_in = 0.F;
    float fade_out = 0.25F;
    float additive = 0.F;
    bool emissive = false;
    float softness = 0.F;
    Orientation orientation = Orientation::camera;
    float stretch = 0.F;
    Range rotation;
    Range spin;
    Sprite sprite = Sprite::soft_disc;
    std::vector<std::string> textures;
    bool animate = false;
    bool collides = false;
    float bounce = 0.3F;
    float friction = 0.7F;
    std::vector<SubEmitter> sub_emitters;
    std::int32_t max_live = 0;  // 0 = the system's budget alone
    Priority priority = Priority::normal;
    float lod_distance = 0.F;  // 0 = never thinned
    std::optional<Graph> graph;
    Simulation simulation = Simulation::cpu;
    bool operator==(const Effect&) const = default;
};

// ---- systems -------------------------------------------------------------------------------------

inline constexpr float kForever = std::numeric_limits<float>::infinity();
inline constexpr std::size_t kMaxEmitters = 64;
inline constexpr std::size_t kMaxParameters = 64;

struct Emitter {
    std::string name;
    std::string effect;
    std::array<float, 3> offset{};
    float delay = 0.F;
    float duration = kForever;
    std::int32_t loops = 1;  // 0 = without end
    float interval = 0.F;
    std::int32_t burst = 0;
    float rate_scale = 1.F;
    float size_scale = 1.F;
    float speed_scale = 1.F;
    std::uint32_t tint = 0xFFFFFFFFU;
    std::optional<std::array<float, 3>> direction;  // instead of the effect's
    bool operator==(const Emitter&) const = default;
};

enum class ParameterType : std::int32_t { scalar, vector, color };

struct Parameter {
    std::string name;
    ParameterType type = ParameterType::scalar;
    std::array<float, 4> value{};
    bool operator==(const Parameter&) const = default;
};

enum class Target : std::int32_t {
    rate, burst, size, speed, tint, direction, offset,  // of one emitter or of all
    light_intensity, light_color, volume                // of the system
};
ParameterType parameter_of(Target target);
bool per_emitter(Target target);

struct Binding {
    std::string parameter;
    Target target = Target::rate;
    std::optional<std::string> emitter;
    float scale = 1.F;
    float bias = 0.F;
    bool operator==(const Binding&) const = default;
};

enum class EventTrigger : std::int32_t { death, collision, custom };

struct EventHandler {
    EventTrigger trigger = EventTrigger::death;
    std::string source;  // an emitter, or a custom event's name
    std::optional<std::string> spawn_into;
    std::int32_t count = 0;
    float inherit = 0.F;
    float chance = 1.F;
    std::optional<std::string> forward;  // the host's event
    std::optional<std::string> sound;
    bool operator==(const EventHandler&) const = default;
};

struct LightKey {
    float time = 0.F;
    float value = 1.F;
    bool operator==(const LightKey&) const = default;
};

struct Light {
    std::uint32_t color = 0xFFFFFFFFU;
    float intensity = 1.F;
    float radius = 8.F;
    std::vector<LightKey> keys;
    bool loop_keys = false;
    float flicker = 0.F;
    float flicker_hz = 0.F;
    std::array<float, 3> offset{};
    bool operator==(const Light&) const = default;
};

struct Sound {
    std::string event;
    std::optional<std::string> file;  // embedded, "sounds/..."
    std::optional<std::string> checksum;
    std::optional<std::string> resource;
    float volume = 1.F;
    float pitch_min = 0.9F;
    float pitch_max = 1.1F;
    bool variation = true;
    [[nodiscard]] bool embedded() const { return file.has_value() && !file->empty(); }
    bool operator==(const Sound&) const = default;
};

enum class CueTrigger : std::int32_t { play, emitter_start, stop };

struct Cue {
    CueTrigger trigger = CueTrigger::play;
    std::optional<std::string> emitter;
    std::string sound;
    float volume = 1.F;
    bool operator==(const Cue&) const = default;
};

struct System {
    std::string name;
    std::vector<Emitter> emitters;
    std::vector<Parameter> parameters;
    std::vector<Binding> bindings;
    std::vector<EventHandler> handlers;
    std::optional<Light> light;
    std::vector<Sound> sounds;
    std::vector<Cue> cues;
    bool operator==(const System&) const = default;
};

// A system that plays `effect` alone: for ever, or `burst` particles once when it has no rate.
System single(const Effect& effect, std::int32_t burst);

// ---- documents ----------------------------------------------------------------------------------

struct EmbeddedSprite {
    std::string name;  // what the effects' textures call it
    Bytes bytes;
    bool operator==(const EmbeddedSprite&) const = default;
};

struct Document {
    std::string author;
    System system;  // its name is the document's id
    std::vector<Effect> effects;  // what sub-emitters spawn before what spawns it
    std::vector<EmbeddedSprite> sprites;
    Files sounds;
    std::vector<std::pair<std::string, std::string>> extensions;      // key, exact JSON text
    std::vector<std::pair<std::string, std::string>> foreign_fields;  // manifest fields not the format's
    Files extra;
    bool operator==(const Document&) const = default;
};

// ---- rules --------------------------------------------------------------------------------------

// Each throws std::invalid_argument saying what is wrong. An effect's graph is only checked as far as it goes without
// compiling it: that is the particle runtime's (EffectCheck).
void validate(const Range& v);
void validate(const SizeKey& v);
void validate(const ColorKey& v);
void validate(const SubEmitter& v);
void validate(const Attribute& v);
void validate(const Node& v);
void validate(const Module& v);
void validate(const Graph& v);
void validate(const Effect& v);
void validate(const Emitter& v);
void validate(const Parameter& v);
void validate(const Binding& v);
void validate(const EventHandler& v);
void validate(const LightKey& v);
void validate(const Light& v);
void validate(const Sound& v);
void validate(const Cue& v);
void validate(const System& v);
void validate(const EmbeddedSprite& v);
void validate(const Document& v);

// Called with every effect that is read; throws std::invalid_argument for one that cannot run.
using EffectCheck = std::function<void(const Effect&)>;

// ---- JSON ---------------------------------------------------------------------------------------

// What a name means that is not among the effects being read: true = the caller has it.
using KnownEffect = std::function<bool(const std::string&)>;

// A library ("openmason.particles" 1), in document order.
std::vector<Effect> read_effects(std::string_view json, const KnownEffect& known = {}, const EffectCheck& check = {});
std::string write_effects(const std::vector<Effect>& effects);
std::string write_effect(const Effect& effect);

Graph read_graph(std::string_view json);
std::string write_graph(const Graph& graph);

std::uint32_t parse_color(std::string_view text);  // #RRGGBB or #RRGGBBAA; std::invalid_argument
std::string format_color(std::uint32_t rgba);

// ---- archives -----------------------------------------------------------------------------------

bool is_archive(std::span<const std::byte> bytes);
Document read(std::span<const std::byte> archive, const EffectCheck& check = {});
Bytes write(const Document& document);

// The system as one JSON text to edit: graphs in their effects, no sprites. with_system_json puts an edited one back;
// everything else of the document stays, except sound files nothing uses any more.
std::string system_json(const Document& document);
Document with_system_json(const Document& document, std::string_view json, const EffectCheck& check = {});

// A document as one JSON text, for what is written by hand: {"format": "openmason.fx", "version": 2, "id", "author",
// "system": system_json}. It has no pictures, sound files, extensions or other files.
std::string write_text(const Document& document);
Document read_text(std::string_view json, const EffectCheck& check = {});

// `effect` alone (single), with what it spawns out of `others`.
Document playing(const Effect& effect, std::int32_t burst, const std::vector<Effect>& others);

// ---- version 1 ----------------------------------------------------------------------------------

// A sprite sheet of effects older than #97: frame f is column f % columns, row f / columns, from the top.
struct Atlas {
    Bytes image;
    std::int32_t columns = 1;
    std::int32_t rows = 1;
};

struct Image {
    enum class State { found, missing, failed } state = State::missing;
    Bytes bytes;
    std::string why;  // failed
};

struct MigrationOptions {
    std::string author;
    std::function<Image(const std::string& texture)> sprites;       // none = every texture stays a name
    std::optional<Atlas> atlas;
    std::function<std::int32_t(const Effect&)> burst;               // none = default_burst
};

struct Migration {
    std::vector<Document> documents;  // one an effect, in the library's order
    std::vector<std::string> warnings;
};

// 60, or 1 for an effect with sub-emitters (a rocket).
std::int32_t default_burst(const Effect& effect);
Migration migrate(std::string_view json, const MigrationOptions& options, const EffectCheck& check = {});

// ---- images -------------------------------------------------------------------------------------

bool is_png(std::span<const std::byte> bytes);
// PNG, or the visible layers of an OMT over one another. Throws format_error.
RgbaImage decode_sprite(const EmbeddedSprite& sprite);

}  // namespace cenda::omformat::omfx
