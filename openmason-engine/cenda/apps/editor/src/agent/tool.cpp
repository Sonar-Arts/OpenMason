#include "agent/tool.hpp"

#include "core/embedded.hpp"

#include <algorithm>

namespace mason::editor::agent {

Tool& ToolGroup::tool(std::string_view name) {
    const auto at = std::ranges::find(tools, name, &Tool::name);
    if (at == tools.end()) throw std::logic_error(id + " has no tool " + std::string(name));
    return *at;
}

ToolGroup contract_group(std::string_view id) {
    const auto text = embedded_file("/agent/tools/" + std::string(id) + ".json");
    if (!text) throw std::logic_error("no contract for the tools of " + std::string(id));
    std::string error;
    const auto read = parse_json(*text, &error);
    if (!read) throw std::logic_error("the contract of " + std::string(id) + ": " + error);
    ToolGroup out{(*read)["id"].as_string(), (*read)["summary"].as_string(), {}};
    if (const Array* const tools = (*read)["tools"].array()) {
        for (const Value& t : *tools) out.tools.push_back({t["name"].as_string(), t["description"].as_string(), t["inputSchema"], {}});
    }
    return out;
}

void ToolBox::add(ToolGroup group) {
    for (std::size_t i = 0; i < group.tools.size(); ++i) {
        const Tool& t = group.tools[i];
        if (!t.run) throw std::logic_error("nothing runs the tool " + t.name);
        if (!places_.try_emplace(t.name, groups_.size(), i).second) throw std::logic_error("two tools are called " + t.name);
    }
    groups_.push_back(std::move(group));
}

const Tool* ToolBox::find(std::string_view name) const {
    const auto at = places_.find(name);
    return at == places_.end() ? nullptr : &groups_[at->second.first].tools[at->second.second];
}

}  // namespace mason::editor::agent
