// The tools a plugin describes (AgentTools, docs/plugins.md "Tools for agents"): each is one of the operations below, on the asset containers the plugin
// names, or a function of its own. Nothing here knows a game: words in the answers are those of the containers' descriptions, and what is in a game's data
// is told by the plugin's scripts (mason.agent, asset/forms.hpp).
#pragma once

#include "agent/asset_desk.hpp"
#include "agent/services.hpp"

#include <map>

namespace mason::editor::agent {

// The groups of all plugins, in the order they were loaded.
std::vector<ToolGroup> plugin_tools(const Services& s, const Contributions& known);
// The kinds of files agents can write that plugins bring (FileType::save).
std::vector<WriteKind> plugin_write_kinds(const Contributions& known);

// ---- What the operations share
struct AssetScope {
    MainThread& main;
    FileWriter& files;
    AssetDesk& desk;
    ModelDesk* models;
    TextureDesk* textures;
    std::vector<const AssetContainer*> containers;  // the tool's
    std::string type;                               // AgentTool::type
    std::map<std::string, std::string> names;       // of the plugin's tools: "list", "export sbo"

    const AssetContainer& container() const { return *containers.front(); }
    std::string name_of(std::string_view operation) const;                           // "asset_list"; the operation when there is no such tool
    std::string name_of(std::string_view operation, const AssetContainer& c) const;  // of those about one container
    std::string extension(const AssetContainer& c) const { return desk.known().file_types.find(c.id)->extension; }
    WriteKind write_kind(const AssetContainer& c) const;  // where a file type does not say it: right in the game
};

Handler asset_list_tool(AssetScope s);
Handler asset_manifest_tool(AssetScope s);
Handler asset_mesh_summary_tool(AssetScope s);
Handler asset_face_data_tool(AssetScope s);
Handler asset_texture_describe_tool(AssetScope s);
Handler asset_texture_export_tool(AssetScope s);
Handler asset_check_winding_tool(AssetScope s);
Handler asset_open_tool(AssetScope s);
Handler asset_export_tool(AssetScope s);
Handler asset_draft_open_tool(AssetScope s);
Handler asset_draft_get_tool(AssetScope s);
Handler asset_draft_set_tool(AssetScope s);
Handler asset_draft_save_tool(AssetScope s);
Handler asset_item_mesh_tool(AssetScope s);

}  // namespace mason::editor::agent
