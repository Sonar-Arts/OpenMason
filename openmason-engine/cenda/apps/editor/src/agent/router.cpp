#include "agent/router.hpp"

#include "agent/base64.hpp"
#include "agent/json_text.hpp"
#include "core/log.hpp"

#include "cenda/tool_catalog.h"

#include <algorithm>
#include <random>

namespace mason::editor::agent {

namespace {

constexpr int kParseError = -32700, kInvalidRequest = -32600, kNoMethod = -32601, kInvalidParams = -32602, kInternal = -32603;
constexpr std::string_view kProtocols[] = {"2025-06-18", "2025-03-26", "2024-11-05"};  // the newest first
constexpr std::string_view kInstructions =
    "Call model_summary to orient yourself and describe_api for conventions, the Lua om cheatsheet, and workflow recipes. Prefer run_lua_script "
    "or run_model_ops for multi-step edits (one call, one undo entry, atomic); single-op tools are for inspection and small tweaks. "
    "Only core tools are listed up front: tool_catalog shows the other groups, tools_enable lists a group's tools, "
    "tool_search + tool_call reaches any single tool.";

constexpr std::string_view kCoreGroups[] = {"core.meta", "core.projects", "core.knowledge"};
struct Profile {
    const char *name, *summary, *groups;
};
constexpr Profile kProfiles[] = {
    {"modeling", "Build and edit a model: parts, geometry, files, face textures, scripts",
     "core.model,core.model-files,core.inspection,core.viewport,scripting.run,texture.faces"},
    {"texturing", "Paint textures: the texture editor and per-face model textures", "texture.editor,texture.faces,core.viewport"},
    {"rigging", "Rig a model: bones, skin weights, sockets, character mapping", "core.bones,core.skin,core.attachments,character,core.viewport"},
    {"animating", "Animate: clips, animation graphs, character, previews", "animation,animgraph,character,core.viewport"},
    {"scenes", "Lay out scenes of model instances", "core.scene,core.viewport"},
};

constexpr std::pair<std::string_view, std::string_view> kRetired[] = {
    {"get_model_info", "use model_summary"},
    {"get_selection", "use model_summary (selection field)"},
    {"focus_camera_on", "use select_part (identical behavior)"},
    {"set_part_transform", "merged into part_transform"},
    {"translate_part", "merged into part_transform (translate field)"},
    {"rotate_part", "merged into part_transform (rotate field)"},
    {"scale_part", "merged into part_transform (scale_by field)"},
    {"list_part_vertices", "merged into part_mesh (include:[\"vertices\"])"},
    {"list_part_edges", "merged into part_mesh (include:[\"edges\"])"},
    {"list_part_faces", "merged into part_mesh (include:[\"faces\"])"},
    {"move_vertex", "merged into part_move (element:\"vertex\")"},
    {"move_edge", "merged into part_move (element:\"edge\")"},
    {"move_face", "merged into part_move (element:\"face\")"},
    {"model_undo", "use undo (domain defaults to model)"},
    {"model_redo", "use redo (domain defaults to model)"},
    {"tex_get_pixel", "use tex_get_region with w=h=1"},
    {"tex_set_pixel", "use tex_set_pixels with one entry"},
    {"tex_fill_canvas", "merged into tex_fill (omit rect)"},
    {"tex_clear_canvas", "use tex_fill with color [0,0,0,0]"},
    {"tex_fill_rect", "merged into tex_fill (rect field)"},
    {"tex_set_active_layer", "use tex_layer_set (active:true)"},
    {"tex_set_layer_visibility", "use tex_layer_set (visible field)"},
    {"tex_rename_layer", "use tex_layer_set (name field)"},
    {"tex_undo", "use undo with domain:\"texture\""},
    {"tex_redo", "use redo with domain:\"texture\""},
    {"tex_draw_rect", "use tex_rect"},
    {"tex_draw_line", "use tex_line"},
    {"tex_flood_fill", "use tex_flood"},
    {"tex_apply_noise", "use tex_noise"},
    {"tex_add_layer", "use tex_layer_add"},
    {"tex_remove_layer", "use tex_layer_remove"},
    {"tex_set_layer", "use tex_layer_set"},
    {"model_face_get_info", "use model_face_list_textures with face_ids + detail:true"},
    {"model_face_get_pixel", "use model_face_get_region with w=h=1"},
    {"model_face_set_pixel", "use model_face_set_pixels with one entry"},
    {"model_face_clear", "use model_face_fill with color [0,0,0,0]"},
    {"model_face_fill_rect", "merged into model_face_fill (rect field)"},
    {"model_face_create_texture", "use model_face_create_textures (works for one face)"},
    {"model_face_open", "sessions retired — model_face_set_pixels/model_face_fill apply directly; multi-step painting: om.tex via run_lua_script"},
    {"model_face_commit", "sessions retired — edits apply immediately, one undo step per call"},
    {"model_face_discard", "sessions retired — edits apply immediately; use undo (model domain) to revert"},
    {"model_face_list_sessions", "sessions retired — there is no session state"},
    {"tex_close_editor", "the texture editor is multi-document — tex_close_document closes one document tab (face tabs flush + save the model)"},
    {"model_face_draw_rect", "script it: om.tex.of(part, face).rect(x,y,w,h,color) via run_lua_script"},
    {"model_face_draw_line", "script it: om.tex.of(part, face).line(x0,y0,x1,y1,color) via run_lua_script"},
    {"model_face_flood_fill", "script it: om.tex.of(part, face).flood(x,y,color) via run_lua_script"},
    {"bone_get_skeleton_info", "use model_summary"},
    {"bone_get_selected", "use model_summary"},
    {"bone_get_head_world", "use bone_get (includes world head/tail)"},
    {"bone_get_tail_world", "use bone_get (includes world head/tail)"},
    {"bone_undo", "use undo with domain:\"bone\""},
    {"bone_redo", "use redo with domain:\"bone\""},
    {"attach_get_info", "use model_summary"},
    {"attach_get_selected", "use model_summary"},
    {"attach_undo", "use undo with domain:\"attach\""},
    {"attach_redo", "use redo with domain:\"attach\""},
    {"anim_open_editor", "use anim_new (model) or anim_open (an .omanim)"},
    {"anim_load", "use anim_open"},
    {"anim_new_clip", "use anim_new"},
    {"anim_list_tracks", "use anim_get_info"},
    {"anim_list_keyframes", "use anim_get_info (key times) or anim_get_pose with layer (values)"},
    {"anim_get_keyframe", "use anim_get_pose with layer"},
    {"anim_apply_pose", "use anim_get_pose"},
    {"anim_set_clip", "use anim_edit with op:\"header\""},
    {"anim_set_layer", "use anim_edit with op:\"clip_layer\""},
    {"anim_insert_keyframe", "use anim_edit with op:\"key\""},
    {"anim_edit_keyframe", "use anim_edit with op:\"key\""},
    {"anim_delete_keyframe", "use anim_edit with op:\"remove_keys\""},
    {"anim_delete_track", "use anim_edit with op:\"track\""},
    {"anim_play", "use anim_transport with action:\"play\""},
    {"anim_pause", "use anim_transport with action:\"pause\""},
    {"anim_stop", "use anim_transport with action:\"pause\""},
    {"anim_set_playhead", "use anim_transport with action:\"seek\" + time"},
    {"anim_save_as", "use anim_save with path"},
    {"anim_undo", "use undo with domain:\"anim\""},
    {"anim_redo", "use redo with domain:\"anim\""},
    {"run_python_script", "scripts are Lua now — run_lua_script has the same om API (describe_api topic scripting shows how to translate one), and run_model_ops takes the steps as JSON"},
};

using Text = std::unique_ptr<ct_text, void (*)(ct_text*)>;
Text owned(ct_text* t) { return {t, ct_text_destroy}; }
std::string text_of(const Text& t) { return {ct_text_data(t.get()), static_cast<std::size_t>(ct_text_size(t.get()))}; }

void check(int32_t status) {
    if (status < 0) throw std::logic_error(std::string("tool catalogue: ") + ct_last_error());
}

std::string random_session() {
    static thread_local std::mt19937_64 random{std::random_device{}()};
    constexpr char kHex[] = "0123456789abcdef";
    std::string out(36, '-');
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (i != 8 && i != 13 && i != 18 && i != 23) out[i] = kHex[random() % 16];
    }
    out[14] = '4';
    return out;
}

Value text_content(std::string text, bool error = false) {
    return Object{{"content", Array{Object{{"type", "text"}, {"text", std::move(text)}}}}, {"isError", error}};
}

struct RpcError : std::runtime_error {
    RpcError(int c, const std::string& message) : std::runtime_error(message), code(c) {}
    int code;
};

}  // namespace

std::string_view retired_tool(std::string_view name) {
    const auto at = std::ranges::find(kRetired, name, &std::pair<std::string_view, std::string_view>::first);
    return at == std::end(kRetired) ? std::string_view() : at->second;
}

Router::Router(const ToolBox& box, std::string preset) : box_(box), preset_(std::move(preset)), catalog_(ct_catalog_create(), ct_catalog_destroy) {
    for (const ToolGroup& g : box.groups()) {
        check(ct_catalog_add_group(catalog_.get(), g.id.c_str(), g.summary.c_str(), std::ranges::contains(kCoreGroups, std::string_view(g.id)) ? CT_GROUP_CORE : 0));
        for (const Tool& t : g.tools) {
            const std::string schema = compact_json(t.schema);
            check(ct_catalog_add_tool(catalog_.get(), g.id.c_str(), t.name.c_str(), t.description.c_str(), schema.data(), static_cast<int64_t>(schema.size())));
        }
    }
    for (const Profile& p : kProfiles) check(ct_catalog_add_profile(catalog_.get(), p.name, p.summary, p.groups));
    check(ct_catalog_seal(catalog_.get()));
}

Router::~Router() = default;

void Router::close_session(const std::string& session) {
    if (!session.empty()) ct_session_close(catalog_.get(), session.c_str());
}

Router::Outcome Router::handle(std::string_view message, const std::string& session, const std::string& preset) {
    Outcome out;
    std::string error;
    const auto read = parse_json(message, &error);
    const Value request = read.value_or(Value());
    const Value* const given = request.find("id");
    const Value id = given ? *given : Value();
    const auto reply = [&](std::string_view key, Value value) {
        out.response = compact_json(Object{{"jsonrpc", "2.0"}, {"id", id}, {std::string(key), std::move(value)}});
        return out;
    };
    try {
        if (!read) throw RpcError(kParseError, "Parse error: " + error);
        if (request["jsonrpc"].as_string() != "2.0") throw RpcError(kInvalidRequest, "Invalid JSON-RPC envelope");
        if (!request["method"].string()) throw RpcError(kInvalidRequest, "Missing method");
        const std::string& method = *request["method"].string();
        const std::string& wanted = preset.empty() ? preset_ : preset;
        if (method == "initialize") {
            out.session = random_session();
            check(ct_session_open(catalog_.get(), out.session.c_str(), wanted.c_str()));
            return reply("result", initialize(request["params"]));
        }
        if (method == "tools/list") {
            check(ct_session_open(catalog_.get(), session.c_str(), preset_.c_str()));  // an id from before a restart
            const Text list = owned(ct_tools_list(catalog_.get(), session.c_str()));
            if (!list) throw std::runtime_error(ct_last_error());
            out.response = R"({"jsonrpc":"2.0","id":)" + compact_json(id) + R"(,"result":)" + text_of(list) + "}";
            return out;
        }
        if (method == "tools/call") return reply("result", call(request["params"], session, out.list_changed));
        if (method == "ping") return reply("result", Object{});
        if (method.starts_with("notifications/")) return out;
        throw RpcError(kNoMethod, "Method not found: " + method);
    } catch (const RpcError& e) {
        return reply("error", Object{{"code", e.code}, {"message", e.what()}});
    } catch (const std::exception& e) {
        log_error("An agent's request failed: {}", e.what());
        return reply("error", Object{{"code", kInternal}, {"message", e.what()}});
    }
}

Value Router::initialize(const Value& params) const {
    const Value& wanted = params["protocolVersion"];
    std::string_view version = kProtocols[std::size(kProtocols) - 1];
    if (wanted.string()) version = std::ranges::contains(kProtocols, std::string_view(*wanted.string())) ? std::string_view(*wanted.string()) : kProtocols[0];
    return Object{{"protocolVersion", version},
                  {"capabilities", Object{{"tools", Object{{"listChanged", true}}}}},
                  {"serverInfo", Object{{"name", "open-mason"}, {"version", "1.0"}}},
                  {"instructions", kInstructions}};
}

Value Router::call(const Value& params, const std::string& session, bool& list_changed) {
    if (!params.object()) throw RpcError(kInvalidParams, "tools/call requires a params object");
    std::string name = params["name"].as_string();
    if (name.find_first_not_of(" \t\r\n") == std::string::npos) throw RpcError(kInvalidParams, "tools/call requires a 'name' string");
    Value arguments = params["arguments"].is_null() ? Value(Object{}) : params["arguments"];

    if (ct_catalog_is_meta(catalog_.get(), name.c_str()) == 1) {
        check(ct_session_open(catalog_.get(), session.c_str(), preset_.c_str()));
        const std::string given = compact_json(arguments);
        int32_t flags = 0, status = CT_OK;
        const bool runs = name == "tool_call";
        const Text result = owned(runs ? ct_resolve_call(catalog_.get(), given.data(), static_cast<int64_t>(given.size()), &status)
                                       : ct_meta_call(catalog_.get(), session.c_str(), name.c_str(), given.data(), static_cast<int64_t>(given.size()), &flags, &status));
        if (!result) {
            const std::string why = ct_last_error(), asked = arguments["name"].as_string();
            const std::string_view retired = status == CT_ERR_UNKNOWN ? retired_tool(asked) : std::string_view();
            return text_content(retired.empty() ? why : "Tool '" + asked + "' was retired: " + std::string(retired), true);
        }
        if (!runs) {
            list_changed = (flags & CT_CALL_LIST_CHANGED) != 0;
            return text_content(text_of(result));
        }
        const Value target = parse_json(text_of(result)).value_or(Value());
        name = target["name"].as_string();
        arguments = target["arguments"];
    }

    // Whether the session lists it does not matter: a list only says what a model sees.
    const Tool* const tool = box_.find(name);
    if (!tool) {
        const std::string_view retired = retired_tool(name);
        throw RpcError(kInvalidParams, retired.empty() ? "Unknown tool: " + name + " (find tools with tool_search)" : "Tool '" + name + "' was retired: " + std::string(retired));
    }
    try {
        const Reply r = tool->run(arguments);
        if (!r.picture) return text_content(r.plain ? r.value->as_string() : compact_json(r.value.value_or(Value())));
        Array content{Object{{"type", "image"}, {"data", base64(r.picture->png)}, {"mimeType", "image/png"}}};
        if (r.value) content.push_back(Object{{"type", "text"}, {"text", compact_json(*r.value)}});
        return Object{{"content", std::move(content)}, {"isError", false}};
    } catch (const Refusal& e) {
        return text_content(e.what(), true);
    } catch (const std::exception& e) {
        log_warning("The tool {} failed: {}", name, e.what());
        return text_content(e.what(), true);
    }
}

}  // namespace mason::editor::agent
