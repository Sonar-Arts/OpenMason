// The editor's workspaces behind the desks of the tools (agent/services.hpp).
#pragma once

#include "agent/animation_desk.hpp"
#include "agent/asset_desk.hpp"
#include "agent/character_desk.hpp"
#include "agent/fx_desk.hpp"
#include "agent/graph_desk.hpp"
#include "agent/model_desk.hpp"
#include "agent/project_desk.hpp"
#include "agent/scene_desk.hpp"
#include "agent/script_desk.hpp"
#include "agent/texture_desk.hpp"
#include "agent/ui_desk.hpp"
#include "agent/view_desk.hpp"

#include <memory>

namespace mason::editor {

class Editor;
class ScriptWindow;

std::unique_ptr<agent::ModelDesk> model_desk(Editor& editor);
std::unique_ptr<agent::AnimationDesk> animation_desk(Editor& editor);
std::unique_ptr<agent::GraphDesk> graph_desk(Editor& editor);
std::unique_ptr<agent::CharacterDesk> character_desk(Editor& editor);
std::unique_ptr<agent::UiDesk> ui_desk(Editor& editor);
std::unique_ptr<agent::FxDesk> fx_desk(Editor& editor);
std::unique_ptr<agent::TextureDesk> texture_desk(Editor& editor);
std::unique_ptr<agent::ViewDesk> view_desk(Editor& editor);
std::unique_ptr<agent::SceneDesk> scene_desk(Editor& editor);
std::unique_ptr<agent::ScriptDesk> script_desk(Editor& editor, const fs::path& config, ScriptWindow& window);
std::unique_ptr<agent::AssetDesk> asset_desk(Editor& editor);

}  // namespace mason::editor
