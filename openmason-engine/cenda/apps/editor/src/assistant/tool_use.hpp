// The editor's tools (agent/tool.hpp) for a model: how they are offered to it, what may run without a question, and what it is told of a result.
#pragma once

#include "agent/tool.hpp"

#include <memory>

namespace mason::editor::assistant {

enum class ToolKind { reads, changes, replaces };  // replaces: what somebody has open
// By its name; one nobody knows changes things.
ToolKind kind_of(std::string_view tool);
std::string_view name_of(ToolKind k);  // "READ_ONLY"

inline constexpr std::size_t kLongestResult = 24'000;  // of what the model is told

Array offered(const agent::ToolBox& box);  // "tools" of a request

struct ToolResult {
    std::string text;  // for the model
    std::shared_ptr<const std::string> png = {};  // for whoever sits here
    bool error = false;
};
// Never throws: what goes wrong is told to the model. arguments: JSON, or blank for none.
ToolResult use(const agent::ToolBox& box, const std::string& tool, std::string_view arguments);

}  // namespace mason::editor::assistant
