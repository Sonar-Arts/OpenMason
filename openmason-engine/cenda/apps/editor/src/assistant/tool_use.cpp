#include "assistant/tool_use.hpp"

#include "agent/json_text.hpp"
#include "assistant/text.hpp"
#include "core/files.hpp"
#include "core/log.hpp"

#include <algorithm>

namespace mason::editor::assistant {

namespace {

constexpr std::string_view kReplaces[] = {"asset_open", "model_open", "model_new", "ui_close"};

// What the beginnings below do not say.
constexpr std::string_view kReads[] = {
    "model_summary", "describe_api", "knowledge", "knowledge_search", "viewport_capture", "canvas_capture",
    // They move the camera or show the gizmo, never the model.
    "viewport_camera_get", "viewport_camera_set", "viewport_camera_frame", "viewport_camera_reset", "viewport_gizmo", "viewport_debug_draw", "viewport_eyes",
    "viewport_held", "viewport_preview", "part_mesh", "tex_editor_status", "validate_model_ops", "script_list", "script_read", "asset_list", "asset_manifest",
    "asset_mesh_summary", "asset_face_data", "asset_texture_describe", "asset_texture_export", "asset_check_winding", "model_describe", "model_check_winding",
    "save_targets", "ui_prompt_status", "sbo_editor_get", "sbe_editor_get", "ui_documents", "ui_tree", "ui_get", "ui_diagnostics", "ui_style_sheets", "ui_capture",
    "ui_console"};
constexpr std::string_view kReadsFrom[] = {"get_", "list_", "inspect_", "tex_describe", "tex_get_", "tex_list_", "model_face_describe", "model_face_get_",
                                           "model_face_list_", "anim_get_", "anim_list_", "bone_get", "bone_list", "attach_get", "attach_list"};

constexpr std::string_view kPictureShown = "[image captured — shown to the user in the chat pane]";

std::string cut(std::string text) {
    const std::size_t n = utf16_length(text);
    if (n <= kLongestResult) return text;
    return std::string(first_units(text, kLongestResult)) + " …[truncated " + std::to_string(n - kLongestResult) + " chars — request a smaller region/page]";
}

std::string close_to(const agent::ToolBox& box, std::string_view name) {
    const std::string wanted = lower(name);
    std::string out;
    int found = 0;
    for (const agent::ToolGroup& g : box.groups()) {
        for (const agent::Tool& t : g.tools) {
            if (!lower(t.name).contains(wanted) && !(wanted.size() > 4 && wanted.contains(std::string_view(t.name).substr(0, 4)))) continue;
            out += (out.empty() ? "" : ", ") + t.name;
            if (++found == 5) return " Did you mean: [" + out + "]?";
        }
    }
    return out.empty() ? out : " Did you mean: [" + out + "]?";
}

}  // namespace

ToolKind kind_of(std::string_view tool) {
    if (std::ranges::contains(kReplaces, tool)) return ToolKind::replaces;
    if (std::ranges::contains(kReads, tool) || std::ranges::any_of(kReadsFrom, [&](std::string_view p) { return tool.starts_with(p); })) return ToolKind::reads;
    return ToolKind::changes;
}

std::string_view name_of(ToolKind k) {
    switch (k) {
        case ToolKind::reads: return "READ_ONLY";
        case ToolKind::changes: return "MUTATING";
        case ToolKind::replaces: break;
    }
    return "REQUIRES_AUTH";
}

Array offered(const agent::ToolBox& box) {
    Array out;
    for (const agent::ToolGroup& g : box.groups()) {
        for (const agent::Tool& t : g.tools) {
            out.push_back(Object{{"type", "function"}, {"function", Object{{"name", t.name}, {"description", t.description}, {"parameters", t.schema}}}});
        }
    }
    return out;
}

ToolResult use(const agent::ToolBox& box, const std::string& name, std::string_view given) {
    const agent::Tool* const tool = box.find(name);
    if (!tool) return {.text = "Error: unknown tool '" + name + "'." + close_to(box, name), .error = true};
    std::string error;
    const auto arguments = blank(given) ? std::optional<Value>(Object{}) : parse_json(given, &error);
    if (!arguments) return {.text = "Error: tool arguments are not valid JSON (" + error + ")", .error = true};
    try {
        const agent::Reply r = tool->run(*arguments);
        ToolResult out;
        if (r.value) out.text = r.plain ? r.value->as_string() : r.value->is_null() ? "ok" : agent::compact_json(*r.value);
        out.text = cut(std::move(out.text));
        if (r.picture) {
            out.png = std::make_shared<const std::string>(r.picture->png);
            out.text = std::string(kPictureShown) + (r.value ? " " + out.text : "");
        }
        return out;
    } catch (const agent::Refusal& e) {
        return {.text = std::string("Error: ") + e.what(), .error = true};
    } catch (const std::exception& e) {
        log_warning("The tool {} failed: {}", name, e.what());
        return {.text = std::string("Error: ") + e.what(), .error = true};
    }
}

}  // namespace mason::editor::assistant
