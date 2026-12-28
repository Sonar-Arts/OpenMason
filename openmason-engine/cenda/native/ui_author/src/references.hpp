// Which elements a document's parts refer to. They do so by node id, so that renaming or moving a node breaks nothing;
// a node's "#name" is a handle for style selectors and scripts, and renaming it changes what they find.
#pragma once

#include "archive.hpp"
#include "style.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui::author {

struct Reference {
    enum class Kind { kClipTrack, kGraphTarget, kOverride, kStateMachine } kind;
    std::string where;   // "animations/open#tracks/0", "graphs/behaviors#nodes/on_resume"
    std::string target;  // the key of an element of an open document
};
std::string_view name(Reference::Kind k);  // "CLIP_TRACK"

std::vector<Reference> references(const Archive& a);
// Those that name no element of the open document; `exists` knows its elements by key.
std::vector<Diagnostic> unresolved(const Archive& a, const std::function<bool(const std::string& key)>& exists);

struct RenameImpact {
    std::string old_name;                      // empty: the node has none, or there is no such node
    Parts<Sheet> sheets;                       // those with a selector to change, changed
    std::vector<std::string> rules;            // the changed ones: "sheet#rules/2"
    std::vector<std::string> script_mentions;  // "script:12" for strings with "#old_name"; Lua is never rewritten
};
RenameImpact rename_impact(const Archive& a, std::string_view node, const std::string& new_name);

}  // namespace mason::ui::author
