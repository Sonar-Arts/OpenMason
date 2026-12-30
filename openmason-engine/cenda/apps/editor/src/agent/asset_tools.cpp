#include "agent/asset_tools.hpp"

#include "core/log.hpp"
#include "plugin/logic.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

struct Operation {
    std::string_view name;
    Handler (*make)(AssetScope);
};
constexpr Operation kOperations[] = {
    {"list", asset_list_tool},
    {"manifest", asset_manifest_tool},
    {"mesh_summary", asset_mesh_summary_tool},
    {"face_data", asset_face_data_tool},
    {"texture_describe", asset_texture_describe_tool},
    {"texture_export", asset_texture_export_tool},
    {"check_winding", asset_check_winding_tool},
    {"open", asset_open_tool},
    {"export", asset_export_tool},
    {"draft_open", asset_draft_open_tool},
    {"draft_get", asset_draft_get_tool},
    {"draft_set", asset_draft_set_tool},
    {"draft_save", asset_draft_save_tool},
    {"item_mesh", asset_item_mesh_tool},
};

bool about_one(std::string_view operation) { return std::ranges::contains(AgentTool::kAboutOne, operation); }

WriteKind kind_of(const FileType& t) {
    return {t.id, t.extension, write_root(t.save.root).value_or(WriteRoot::project), t.save.folder, t.save.name};
}

// A text it returns is sent as it is.
Handler scripted(MainThread& main, std::function<Value(const Value&)> run) {
    return [&main, run = std::move(run)](const Value& args) {
        Value out = main.run([&] {
            try {
                return run(args);
            } catch (const std::exception& e) {
                log_warning("A tool of a plugin failed: {}", e.what());
                throw Refusal(without_trace(e.what()));
            }
        });
        return out.string() ? Reply::words(*out.string()) : Reply(std::move(out));
    };
}

std::map<std::string, std::string> names_in(const Contributions& known, const std::string& owner) {
    std::map<std::string, std::string> out;
    for (const AgentTools* g : known.agent_tools.all()) {
        if (known.agent_tools.owner_of(g->id) != owner) continue;
        for (const AgentTool& t : g->tools) {
            if (!t.operation.empty()) out.try_emplace(about_one(t.operation) ? t.operation + " " + t.file_types.front() : t.operation, t.name);
        }
    }
    return out;
}

Handler operation(const Services& s, const Contributions& known, const AgentTool& t, std::map<std::string, std::string> names) {
    const auto at = std::ranges::find(kOperations, t.operation, &Operation::name);
    if (at == std::end(kOperations) || !s.assets) throw std::logic_error("nothing runs the tool " + t.name);
    AssetScope scope{s.main, s.files, *s.assets, s.models, s.textures, {}, t.type, std::move(names)};
    for (const std::string& type : t.file_types) scope.containers.push_back(known.asset_containers.find(type));
    return at->make(std::move(scope));
}

}  // namespace

std::string AssetScope::name_of(std::string_view operation) const {
    const auto at = names.find(std::string(operation));
    return at == names.end() ? std::string(operation) : at->second;
}
std::string AssetScope::name_of(std::string_view operation, const AssetContainer& c) const { return name_of(std::string(operation) + " " + c.id); }

WriteKind AssetScope::write_kind(const AssetContainer& c) const {
    const FileType& t = *desk.known().file_types.find(c.id);
    if (!t.save.root.empty()) return kind_of(t);
    return {t.id, t.extension, WriteRoot::target, "", c.file_name};
}

std::vector<ToolGroup> plugin_tools(const Services& s, const Contributions& known) {
    std::vector<ToolGroup> out;
    for (const AgentTools* g : known.agent_tools.all()) {
        const auto names = names_in(known, known.agent_tools.owner_of(g->id));
        ToolGroup group{g->id, g->summary, {}};
        for (const AgentTool& t : g->tools) {
            group.tools.push_back({t.name, t.description, t.schema, t.operation.empty() ? scripted(s.main, t.run) : operation(s, known, t, names)});
        }
        out.push_back(std::move(group));
    }
    return out;
}

std::vector<WriteKind> plugin_write_kinds(const Contributions& known) {
    std::vector<WriteKind> out;
    for (const FileType* t : known.file_types.all()) {
        if (!t->save.root.empty()) out.push_back(kind_of(*t));
    }
    return out;
}

}  // namespace mason::editor::agent
