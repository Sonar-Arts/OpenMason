// What the tools work on. A "desk" is what a workspace has open, as tools see it: the editor puts its workspaces behind them (app/agent), tests
// and the command line put documents there without a window. Desks are used on the editor's thread alone.
#pragma once

#include "agent/file_writer.hpp"
#include "agent/main_thread.hpp"
#include "agent/tool.hpp"
#include "core/history.hpp"
#include "paint/pixels.hpp"

namespace mason::editor::agent {

class ProjectDesk;
class ModelDesk;
class SceneDesk;
class ViewDesk;
class TextureDesk;
class AnimationDesk;
class GraphDesk;
class CharacterDesk;
class UiDesk;
class ScriptDesk;
class FxDesk;
class AssetDesk;

struct Services {
    MainThread& main;
    FileWriter& files;
    ProjectDesk* projects = nullptr;
    ModelDesk* models = nullptr;
    SceneDesk* scenes = nullptr;
    ViewDesk* view = nullptr;
    TextureDesk* textures = nullptr;
    AnimationDesk* animations = nullptr;
    GraphDesk* graphs = nullptr;
    CharacterDesk* characters = nullptr;
    UiDesk* uis = nullptr;
    ScriptDesk* scripts = nullptr;
    FxDesk* fx = nullptr;
    AssetDesk* assets = nullptr;

    // For undo and redo: the history of the "texture" or the "anim"ation in front, or null.
    std::function<History*(std::string_view domain)> history = {};
    // What the Texture Editor shows, its visible layers over each other; null when nothing is open there.
    std::function<std::shared_ptr<const paint::Pixels>()> painted = {};
};

// A group each; the names are those of the contract. They keep what they need of the services, which have to outlive them.
ToolGroup save_tools(const Services& s);
ToolGroup project_tools(const Services& s);
ToolGroup model_file_tools(const Services& s);
ToolGroup model_tools(const Services& s);
ToolGroup bone_tools(const Services& s);
ToolGroup skin_tools(const Services& s);
ToolGroup socket_tools(const Services& s);
ToolGroup viewport_tools(const Services& s);
ToolGroup scene_tools(const Services& s);
ToolGroup inspection_tools(const Services& s);
ToolGroup meta_tools(const Services& s);  // without describe_api: handle_guide (guide.hpp)
ToolGroup ui_tools(const Services& s);
ToolGroup texture_tools(const Services& s);
ToolGroup face_texture_tools(const Services& s);
ToolGroup animation_tools(const Services& s);
ToolGroup script_tools(const Services& s);
ToolGroup script_library_tools(const Services& s);
ToolGroup fx_tools(const Services& s);
ToolGroup character_tools(const Services& s);
ToolGroup graph_tools(const Services& s);
// Those of plugins: asset_tools.hpp.

}  // namespace mason::editor::agent
