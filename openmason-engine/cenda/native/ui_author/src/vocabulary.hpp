// The words and names a document may use: ids, references, widgets, and the features a document has to declare.
#pragma once

#include "archive.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui::author {

// --- Names (wire contract section 4) ----------------------------------------------------------------------

bool is_logical_id(std::string_view s);  // "stonebreak:ui/pause_menu"
bool is_local_id(std::string_view s);    // nodes, functions, variables
bool is_part_id(std::string_view s);     // sheets, graphs, clips, scripts inside the archive
bool is_widget_type(std::string_view s);
bool is_node_kind(std::string_view s);
bool is_sha256(std::string_view s);
bool is_data_path(std::string_view s);
bool is_override_target(std::string_view s);
std::string target_problem(std::string_view target);  // "prop:text", "style:color", "class:active"; empty: none
inline bool is_dependency_ref(std::string_view ref) { return ref.contains(':'); }

struct SpriteRef {  // "<sheet>#<name>"
    std::string sheet, name;
    std::string text() const { return sheet + "#" + name; }
};
std::optional<SpriteRef> parse_sprite_ref(std::string_view value);

// The entry a part is stored in.
std::string style_entry(std::string_view id);
std::string graph_entry(std::string_view id);
std::string animation_entry(std::string_view id);
std::string state_machine_entry(std::string_view id);
std::string script_entry(std::string_view id);
// The id between `folder` and `suffix`, or none when `name` is not such an entry.
std::optional<std::string> part_in(std::string_view name, std::string_view folder, std::string_view suffix);

inline constexpr std::string_view kManifest = "manifest.json", kDocument = "document.json", kDependencies = "dependencies.json";
inline constexpr std::string_view kAssets = "assets/", kEditor = "editor/";

// --- Widgets ----------------------------------------------------------------------------------------------

std::span<const std::string_view> built_in_widgets();
int supported_widget_version(std::string_view type);  // 0: not built in
// Bare names of a game's widgets, from before they had a namespace: legacy name -> namespaced type. A game registers its
// own; process-wide.
void set_widget_aliases(std::map<std::string, std::string, std::less<>> aliases);
bool is_widget_alias(std::string_view type);

// --- Features ---------------------------------------------------------------------------------------------

namespace feature {
inline constexpr std::string_view kScroll = "ui-scroll", kInput = "ui-input", kL10n = "ui-l10n", kData = "ui-data", kCanvas = "ui-canvas",
                                  kSprites = "ui-sprites", kStates = "ui-states", kText = "ui-text", kCursor = "ui-cursor", kMotion = "ui-motion",
                                  kLayers = "ui-layers", kMasonry = "ui-masonry";
}

bool is_supported_feature(std::string_view name);
// The feature a use needs; empty: none.
std::string_view widget_feature(std::string_view type);
std::string_view prop_feature(std::string_view prop);
std::string_view style_feature(std::string_view property, const Value& value);
std::string_view track_feature(std::string_view property);
std::string_view selector_feature(std::string_view selector);
// Properties with a feature of their own: name -> feature.
const std::map<std::string_view, std::string_view>& prop_features();

// The first reference to a sprite of a sheet in the dependency table; empty: none.
std::string first_sprite_ref(const Archive& a);
// Every feature the document uses, sorted.
std::vector<std::string> used_features(const Archive& a);
// Declares what the document uses.
void infer_features(Archive& a);
// Declares the features files used before they existed, and says so.
void imply_retro_gated(Archive& a, Findings& findings);

}  // namespace mason::ui::author
