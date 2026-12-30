#include "agent/services.hpp"

namespace mason::editor::agent {

ToolGroup save_tools(const Services& s) {
    ToolGroup g = contract_group("core.save");
    g.handle("save_targets", [&files = s.files, &main = s.main](const Value&) { return main.run([&] { return files.targets(); }); });
    g.handle("ui_prompt_status", [&files = s.files](const Value&) { return files.prompt_status(); });
    return g;
}

}  // namespace mason::editor::agent
