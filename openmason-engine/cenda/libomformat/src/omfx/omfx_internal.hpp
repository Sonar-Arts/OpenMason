// What the .omfx codec's files share.
#pragma once

#include "omformat/omfx.hpp"
#include "json_util.hpp"
#include "omo_json.hpp"

#include <yyjson.h>

#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace cenda::omformat::omfx::detail {

inline constexpr const char* kManifest = "manifest.json";
inline constexpr const char* kFormat = "openmason.fx";
inline constexpr int kVersion = 2;
inline constexpr const char* kSystem = "system.json";
inline constexpr const char* kGraphs = "graphs/";
inline constexpr const char* kTextures = "textures/";
inline constexpr const char* kSounds = "sounds/";

// ---- text ----

inline void append(std::string& out, const char* s) { out += s; }
inline void append(std::string& out, const std::string& s) { out += s; }
inline void append(std::string& out, float v) { jackson::Writer w(false); w.number(v); out += w.take(); }
template <class Integer>
    requires std::is_integral_v<Integer>
void append(std::string& out, Integer v) { out += std::to_string(v); }

template <class... Parts>
std::string cat(const Parts&... parts) {
    std::string out;
    (append(out, parts), ...);
    return out;
}

template <class... Parts>
[[noreturn]] void refuse(const Parts&... parts) {
    throw std::invalid_argument(cat(parts...));
}

bool blank(std::string_view s);
std::string trimmed(std::string_view s);
std::string lower(std::string_view s);
std::string shout(std::string_view s);  // upper case

// ---- the names of enum values, as the files spell them (index = value) ----

template <class E>
struct Names;

template <> struct Names<ValueType> { static constexpr const char* type = "FxType"; static constexpr const char* all[] = {"float", "vec3"}; };
template <> struct Names<Stage> { static constexpr const char* type = "FxStageKind"; static constexpr const char* all[] = {"emitter_spawn", "emitter_update", "particle_spawn", "particle_update", "event", "render"}; };
template <> struct Names<Op> {
    static constexpr const char* type = "FxOp";
    static constexpr const char* all[] = {"const", "read", "dt", "wind", "random", "write", "add", "sub", "mul", "div", "min", "max", "neg", "abs",
                                          "sqrt", "sin", "cos", "exp", "floor", "lerp", "clamp", "vec3", "x", "y", "z", "dot", "cross", "length",
                                          "normalize", "curve", "noise", "curl", "collide", "trail"};
};
template <> struct Names<Shape> { static constexpr const char* type = "EmitterShape"; static constexpr const char* all[] = {"point", "sphere", "box", "disc"}; };
template <> struct Names<Sprite> { static constexpr const char* type = "Sprite"; static constexpr const char* all[] = {"soft_disc", "square", "texture"}; };
template <> struct Names<Orientation> { static constexpr const char* type = "Orientation"; static constexpr const char* all[] = {"camera", "velocity", "axis_y", "flat"}; };
template <> struct Names<Priority> { static constexpr const char* type = "Priority"; static constexpr const char* all[] = {"ambient", "normal", "critical"}; };
template <> struct Names<Trigger> { static constexpr const char* type = "Trigger"; static constexpr const char* all[] = {"birth", "death", "collision", "trail"}; };
template <> struct Names<Simulation> { static constexpr const char* type = "Simulation"; static constexpr const char* all[] = {"cpu", "gpu"}; };
template <> struct Names<ParameterType> { static constexpr const char* type = "Type"; static constexpr const char* all[] = {"float", "vector", "color"}; };
template <> struct Names<Target> { static constexpr const char* type = "Target"; static constexpr const char* all[] = {"rate", "burst", "size", "speed", "tint", "direction", "offset", "light_intensity", "light_color", "volume"}; };
template <> struct Names<EventTrigger> { static constexpr const char* type = "Trigger"; static constexpr const char* all[] = {"death", "collision", "custom"}; };
template <> struct Names<CueTrigger> { static constexpr const char* type = "Trigger"; static constexpr const char* all[] = {"play", "emitter_start", "stop"}; };

template <class E>
const char* name_of(E v) {
    return Names<E>::all[static_cast<std::size_t>(v)];
}

// ---- entries ----

void check_entry_name(const std::string& path);  // refuses what could leave a folder
bool is_reserved(const std::string& path);
bool is_sound_path(const std::string& path);
std::string sha256(std::span<const std::byte> data);  // lower-case hex
std::string_view text_of(const Bytes& data);
Bytes bytes_of(std::string_view text);

// ---- archives (archive.cpp) ----

// The files of a zip that is safe to take in. `kind`: what messages call it (".omfx").
Files entries_of(std::span<const std::byte> archive, const std::string& kind);
Document document_of(const Files& entries, const EffectCheck& check);
std::vector<ZipEntry> entries_for(const Document& document);  // the manifest first
void write_foreign(jackson::Writer& w, const Document& document);  // manifest fields that are not the format's, extensions

// ---- JSON (json.cpp) ----

json::DocPtr parse(std::string_view text, const std::string& what);  // an object, or format_error
json::DocPtr parse_library(std::string_view text);  // of version 1
// The members of an object with their exact text; the text is known to be valid.
std::vector<std::pair<std::string, std::string>> raw_members(std::string_view object);

// The graph an effect keeps in a file of its own.
using GraphFile = std::function<Graph(const std::string& effect, const std::string& path)>;

std::vector<Effect> parse_effects(yyjson_val* list, const GraphFile& graph_file, const KnownEffect& known,
                                  const EffectCheck& check);
Graph parse_graph(yyjson_val* root);

// What reading a system finds besides the system.
struct SystemParts {
    System system;
    std::vector<Effect> effects;
    std::vector<std::pair<std::string, std::string>> sprites;  // name, file
};
SystemParts parse_system(const std::string& id, yyjson_val* root, const GraphFile& graph_file, const EffectCheck& check);

// `graph_paths`: where each effect's graph went (empty: into the effect). `sprite_files` null: no sprites member.
std::string system_text(const Document& document, const std::map<std::string, std::string>& graph_paths,
                        const std::vector<std::pair<std::string, std::string>>* sprite_files);

}  // namespace cenda::omformat::omfx::detail
