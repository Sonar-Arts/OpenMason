// Cenda tool catalog (OpenMason #176) conformance: define / seal rules, the default list (catalog + core groups),
// byte costs (a group's cost is exactly what enabling it adds to tools/list), per-session enabled sets, profiles and
// presets, tools_enable / tools_disable results and the list-changed flag, search ranking, the tool_call schema
// check, lenient sessions (unknown ids open themselves) and the session cap. Plain asserts.

#include "cenda/tool_catalog.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

std::string take(ct_text* t) {
    if (t == nullptr) return "<null: " + std::string(ct_last_error()) + ">";
    std::string out(ct_text_data(t), static_cast<size_t>(ct_text_size(t)));
    ct_text_destroy(t);
    return out;
}

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

size_t count(const std::string& text, const char* part) {
    size_t n = 0;
    for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
    return n;
}

std::string list(ct_catalog* c, const char* session) { return take(ct_tools_list(c, session)); }

std::string meta(ct_catalog* c, const char* session, const char* name, const char* args, int32_t* flags = nullptr,
                 int32_t* status = nullptr) {
    return take(ct_meta_call(c, session, name, args, -1, flags, status));
}

const char* kNoArgs = R"({"type":"object","properties":{}})";

ct_catalog* sample() {
    ct_catalog* c = ct_catalog_create();
    CHECK(ct_catalog_add_group(c, "core.meta", "Orientation", CT_GROUP_CORE) == CT_OK);
    CHECK(ct_catalog_add_tool(c, "core.meta", "model_summary", "One-call digest of the open model.", kNoArgs, -1) ==
          CT_OK);
    CHECK(ct_catalog_add_group(c, "texture.faces", "Paint the textures of model faces", 0) == CT_OK);
    CHECK(ct_catalog_add_tool(
              c, "texture.faces", "model_face_fill", "Fill a face texture (or a rect of it) with one colour.",
              R"({"type":"object","properties":{"part":{"type":"string","description":"Part"},"face":{"type":"integer"},)"
              R"("color":{"type":"array","items":{"type":"integer"},"minItems":4,"maxItems":4},)"
              R"("mode":{"type":"string","enum":["replace","blend"]}},"required":["part","face","color"]})",
              -1) == CT_OK);
    CHECK(ct_catalog_add_tool(c, "texture.faces", "model_face_get_region", "Read the pixels of a face texture.",
                              R"({ "type" : "object", "properties" : { "part" : { "type" : "string" } } })", -1) ==
          CT_OK);
    CHECK(ct_catalog_add_group(c, "core.bones", nullptr, 0) == CT_OK);
    CHECK(ct_catalog_add_tool(c, "core.bones", "bone_create", "Create a bone of the skeleton.", kNoArgs, -1) == CT_OK);
    CHECK(ct_catalog_add_tool(c, "core.bones", "bone_list", "List bones; paint is not what this does.", kNoArgs, -1) ==
          CT_OK);
    CHECK(ct_catalog_add_profile(c, "texturing", "Texture work", "texture.faces, texture.missing") == CT_OK);
    return c;
}

void test_define_and_seal() {
    ct_catalog* c = sample();
    // Before the seal nothing can be listed or called.
    CHECK(ct_tools_list(c, nullptr) == nullptr);
    CHECK(ct_session_open(c, "s", nullptr) == CT_ERR_STATE);
    CHECK(ct_catalog_group_bytes(c, "core.meta") == CT_ERR_STATE);
    // Definition errors.
    CHECK(ct_catalog_add_group(c, "core.meta", "", 0) == CT_ERR_ARG);
    CHECK(ct_catalog_add_group(c, "catalog", "", 0) == CT_ERR_ARG);
    CHECK(ct_catalog_add_group(c, "all", "", 0) == CT_ERR_ARG);
    CHECK(ct_catalog_add_group(c, "texturing", "", 0) == CT_ERR_ARG);  // a profile's name
    CHECK(ct_catalog_add_group(c, "x", "", 64) == CT_ERR_ARG);
    CHECK(ct_catalog_add_tool(c, "nope", "t", "d", kNoArgs, -1) == CT_ERR_UNKNOWN);
    CHECK(ct_catalog_add_tool(c, "core.meta", "model_summary", "d", kNoArgs, -1) == CT_ERR_ARG);
    CHECK(ct_catalog_add_tool(c, "core.meta", "tool_call", "d", kNoArgs, -1) == CT_ERR_ARG);
    CHECK(ct_catalog_add_tool(c, "core.meta", "bad", "d", "[1,2]", -1) == CT_ERR_FORMAT);
    CHECK(ct_catalog_add_tool(c, "core.meta", "bad", "d", "{not json", -1) == CT_ERR_FORMAT);
    CHECK(has(ct_last_error(), "bad"));
    CHECK(ct_catalog_add_profile(c, "core.bones", "", "x") == CT_ERR_ARG);
    CHECK(ct_catalog_add_profile(c, "all", "", "x") == CT_ERR_ARG);

    CHECK(ct_catalog_seal(c) == CT_OK);
    CHECK(ct_catalog_seal(c) == CT_OK);
    CHECK(std::strlen(ct_last_error()) == 0);
    CHECK(ct_catalog_add_group(c, "late", "", 0) == CT_ERR_STATE);
    CHECK(ct_catalog_add_tool(c, "core.meta", "late", "d", kNoArgs, -1) == CT_ERR_STATE);
    CHECK(ct_catalog_add_profile(c, "late", "", "") == CT_ERR_STATE);

    CHECK(ct_catalog_group_count(c) == 4);  // 3 + catalog
    CHECK(ct_catalog_tool_count(c) == 10);  // 5 + the catalog's 5
    CHECK(ct_catalog_default_tool_count(c) == 6);
    CHECK(ct_catalog_is_meta(c, "tool_search") == 1);
    CHECK(ct_catalog_is_meta(c, "tools_enable") == 1);
    CHECK(ct_catalog_is_meta(c, "model_summary") == 0);
    CHECK(take(ct_catalog_tool_group(c, "bone_list")) == "core.bones");
    CHECK(take(ct_catalog_tool_group(c, "tool_call")) == "catalog");
    CHECK(ct_catalog_tool_group(c, "nope") == nullptr);
    ct_catalog_destroy(c);
}

void test_list_and_bytes() {
    ct_catalog* c = sample();
    ct_catalog_seal(c);

    const std::string fresh = list(c, "a");
    CHECK(fresh.rfind("{\"tools\":[{\"name\":\"tool_catalog\"", 0) == 0);  // the catalog's tools come first
    CHECK(count(fresh, "{\"name\":\"") == 6);
    CHECK(has(fresh, "\"name\":\"model_summary\""));
    CHECK(!has(fresh, "model_face_fill"));
    CHECK(!has(fresh, "bone_create"));
    CHECK(ct_catalog_default_bytes(c) == static_cast<int64_t>(fresh.size()));
    // The schema is minified in the entry.
    CHECK(has(list(c, "all-on"), "bone") == false);

    int32_t flags = 0;
    const std::string enabled = meta(c, "a", "tools_enable", R"({"groups":["texture.faces"]})", &flags);
    CHECK(flags == CT_CALL_LIST_CHANGED);
    CHECK(has(enabled, R"("enabled":["texture.faces"])"));
    CHECK(has(enabled, R"("added":["texture.faces"])"));
    CHECK(has(enabled, R"("tools_added":2)"));
    CHECK(has(enabled, R"("list_changed":true)"));

    const std::string more = list(c, "a");
    CHECK(has(more, R"({"name":"model_face_get_region","description":"Read the pixels of a face texture.",)"
                    R"("inputSchema":{"type":"object","properties":{"part":{"type":"string"}}}})"));
    // A group's byte cost is exactly what listing it adds (its entries, the commas between them, and one more).
    const int64_t faces = ct_catalog_group_bytes(c, "texture.faces");
    CHECK(static_cast<int64_t>(more.size() - fresh.size()) == faces + 1);
    CHECK(has(enabled, ("\"bytes_added\":" + std::to_string(faces + 1)).c_str()));
    CHECK(ct_catalog_group_bytes(c, "nope") == CT_ERR_UNKNOWN);

    // Everything on = the whole surface: its cost is the sum of the groups plus the commas between them.
    meta(c, "a", "tools_enable", R"({"groups":["all"]})");
    const std::string whole = list(c, "a");
    CHECK(count(whole, "{\"name\":\"") == 10);
    CHECK(static_cast<int64_t>(whole.size()) == ct_catalog_group_bytes(c, nullptr) + 12);  // {"tools":[ ... ]}
    CHECK(ct_catalog_group_bytes(c, "") == ct_catalog_group_bytes(c, "catalog") + ct_catalog_group_bytes(c, "core.meta") +
                                               faces + ct_catalog_group_bytes(c, "core.bones") + 3);

    // Another session is untouched.
    CHECK(list(c, "b") == fresh);
    ct_catalog_destroy(c);
}

void test_enable_disable() {
    ct_catalog* c = sample();
    ct_catalog_seal(c);
    int32_t flags = 0;
    int32_t status = 0;

    // A profile enables its groups; the group that does not exist is skipped.
    std::string r = meta(c, "s", "tools_enable", R"({"groups":["texturing"]})", &flags);
    CHECK(flags == CT_CALL_LIST_CHANGED);
    CHECK(has(r, R"("added":["texture.faces"])"));
    // Again: nothing changes, no flag.
    r = meta(c, "s", "tools_enable", R"({"groups":["texture.faces"]})", &flags);
    CHECK(flags == 0);
    CHECK(has(r, R"("list_changed":false)"));
    CHECK(has(r, R"("added":[])"));
    // A core group is accepted and changes nothing.
    r = meta(c, "s", "tools_enable", R"({"groups":["core.meta","catalog"]})", &flags);
    CHECK(flags == 0);
    CHECK(has(r, R"("enabled":["texture.faces"])"));
    // A single string works too.
    r = meta(c, "s", "tools_enable", R"({"groups":"core.bones"})", &flags);
    CHECK(flags == CT_CALL_LIST_CHANGED);
    CHECK(has(r, R"("enabled":["texture.faces","core.bones"])"));

    // Unknown names fail the whole call and teach the names.
    CHECK(ct_meta_call(c, "s", "tools_enable", R"({"groups":["texture.faces","nope"]})", -1, &flags, &status) ==
          nullptr);
    CHECK(status == CT_ERR_UNKNOWN);
    CHECK(flags == 0);
    CHECK(has(ct_last_error(), "'nope'"));
    CHECK(has(ct_last_error(), "core.bones"));
    CHECK(has(ct_last_error(), "texturing"));
    CHECK(ct_meta_call(c, "s", "tools_enable", "{}", -1, &flags, &status) == nullptr);
    CHECK(status == CT_ERR_ARG);
    CHECK(ct_meta_call(c, "s", "tools_enable", R"({"groups":[1]})", -1, &flags, &status) == nullptr);
    CHECK(status == CT_ERR_FORMAT);
    CHECK(ct_meta_call(c, "s", "tools_enable", "[]", -1, &flags, &status) == nullptr);
    CHECK(status == CT_ERR_FORMAT);
    CHECK(ct_meta_call(c, "s", "model_summary", "{}", -1, &flags, &status) == nullptr);
    CHECK(status == CT_ERR_UNKNOWN);

    r = meta(c, "s", "tools_disable", R"({"groups":["core.bones"]})", &flags);
    CHECK(flags == CT_CALL_LIST_CHANGED);
    CHECK(has(r, R"("removed":["core.bones"])"));
    CHECK(has(r, R"("enabled":["texture.faces"])"));
    CHECK(!has(list(c, "s"), "bone_create"));
    r = meta(c, "s", "tools_disable", R"({"groups":["all"]})", &flags);
    CHECK(flags == CT_CALL_LIST_CHANGED);
    CHECK(has(r, R"("enabled":[])"));
    CHECK(list(c, "s") == list(c, "fresh"));
    // Core tools cannot be dropped.
    r = meta(c, "s", "tools_disable", R"({"groups":["core.meta"]})", &flags);
    CHECK(flags == 0);
    CHECK(has(list(c, "s"), "model_summary"));

    // tool_catalog: every group with its cost and state, the profiles, the totals.
    meta(c, "s", "tools_enable", R"({"groups":["core.bones"]})");
    r = meta(c, "s", "tool_catalog", nullptr, &flags, &status);
    CHECK(status == CT_OK);
    CHECK(flags == 0);
    CHECK(has(r, R"({"id":"core.meta","summary":"Orientation","tools":1,)"));
    CHECK(has(r, R"("core":true,"listed":true})"));
    CHECK(has(r, R"("id":"texture.faces","summary":"Paint the textures of model faces","tools":2,)"));
    CHECK(has(r, R"("core":false,"listed":false})"));
    // A group without a purpose is described by its tools.
    CHECK(has(r, R"("id":"core.bones","summary":"bone_create, bone_list","tools":2,)"));
    CHECK(has(r, R"("core":false,"listed":true})"));
    CHECK(has(r, R"("id":"catalog")"));
    CHECK(has(r, R"({"name":"texturing","summary":"Texture work","groups":["texture.faces"]})"));
    CHECK(has(r, R"({"name":"all",)"));
    CHECK(has(r, R"("listed":{"tools":8,)"));
    CHECK(has(r, R"("total":{"tools":10,)"));
    ct_catalog_destroy(c);
}

void test_sessions() {
    ct_catalog* c = sample();
    ct_catalog_seal(c);
    CHECK(ct_session_count(c) == 0);
    CHECK(ct_session_open(c, "p", "texturing, nope ,core.meta") == 1);
    CHECK(ct_session_open(c, "p", "all") == 0);  // exists: the preset is ignored
    CHECK(has(list(c, "p"), "model_face_fill"));
    CHECK(!has(list(c, "p"), "bone_create"));
    // The preset does not count core groups as enabled.
    CHECK(has(meta(c, "p", "tools_disable", R"({"groups":["all"]})"), R"("removed":["texture.faces"])"));
    CHECK(ct_session_open(c, "everything", "all") == 1);
    CHECK(has(list(c, "everything"), "bone_create"));

    // NULL and "" are the same default session; an unknown id opens itself.
    meta(c, nullptr, "tools_enable", R"({"groups":["core.bones"]})");
    CHECK(has(list(c, ""), "bone_create"));
    CHECK(!has(list(c, "never-opened"), "bone_create"));
    CHECK(ct_session_count(c) == 4);
    CHECK(ct_session_close(c, "p") == 1);
    CHECK(ct_session_close(c, "p") == 0);
    CHECK(ct_session_close(c, nullptr) == 1);
    CHECK(!has(list(c, nullptr), "bone_create"));

    // The cap closes the least recently used session, never the default one.
    meta(c, "keep", "tools_enable", R"({"groups":["core.bones"]})");
    meta(c, "", "tools_enable", R"({"groups":["core.bones"]})");
    for (int i = 0; i < CT_MAX_SESSIONS + 20; ++i) {
        list(c, ("s" + std::to_string(i)).c_str());
        if (i % 50 == 0) list(c, "keep");
    }
    CHECK(ct_session_count(c) == CT_MAX_SESSIONS);
    CHECK(has(list(c, "keep"), "bone_create"));
    CHECK(has(list(c, ""), "bone_create"));
    CHECK(ct_session_open(c, "s0", nullptr) == 1);  // was evicted
    ct_catalog_destroy(c);
}

void test_search() {
    ct_catalog* c = sample();
    ct_catalog_seal(c);
    int32_t status = 0;

    // Name words beat description words: bone_list only mentions "paint".
    std::string r = meta(c, "s", "tool_search", R"({"query":"fill a face"})");
    CHECK(has(r, R"("total":2)"));
    CHECK(r.find("model_face_fill") < r.find("model_face_get_region"));
    CHECK(has(r, R"({"name":"model_face_fill","group":"texture.faces","listed":false,"description":"Fill a face)"));
    CHECK(!has(r, "inputSchema"));

    // Plural query words find singular names; the group id counts.
    r = meta(c, "s", "tool_search", R"({"query":"bones"})");
    CHECK(has(r, R"("total":2)"));
    CHECK(has(r, "bone_create"));
    r = meta(c, "s", "tool_search", R"({"query":"texture"})");
    CHECK(has(r, "model_face_fill"));
    CHECK(has(r, "model_face_get_region"));

    // An exact name comes first and can carry its schema.
    r = meta(c, "s", "tool_search", R"({"query":"bone_list","schemas":true,"limit":1})");
    CHECK(has(r, R"("matches":[{"name":"bone_list")"));
    CHECK(has(r, R"("inputSchema":{"type":"object","properties":{}})"));
    CHECK(count(r, "{\"name\":\"") == 1);  // the limit; `total` still counts every tool sharing a word

    // A group alone lists it; with a query it filters.
    r = meta(c, "s", "tool_search", R"({"group":"texture.faces"})");
    CHECK(has(r, R"("total":2)"));
    r = meta(c, "s", "tool_search", R"({"query":"bone","group":"texture.faces"})");
    CHECK(has(r, R"("total":0)"));
    CHECK(has(r, "hint"));

    // Listed state follows the session; the catalog's own tools are found too.
    meta(c, "s", "tools_enable", R"({"groups":["core.bones"]})");
    r = meta(c, "s", "tool_search", R"({"query":"create bone"})");
    CHECK(has(r, R"({"name":"bone_create","group":"core.bones","listed":true,)"));
    r = meta(c, "s", "tool_search", R"({"query":"enable groups"})");
    CHECK(has(r, R"("name":"tools_enable")"));

    CHECK(ct_meta_call(c, "s", "tool_search", "{}", -1, nullptr, &status) == nullptr);
    CHECK(status == CT_ERR_ARG);
    CHECK(ct_meta_call(c, "s", "tool_search", R"({"query":"  ,, "})", -1, nullptr, &status) == nullptr);
    CHECK(status == CT_ERR_ARG);
    CHECK(ct_meta_call(c, "s", "tool_search", R"({"query":7})", -1, nullptr, &status) == nullptr);
    CHECK(status == CT_ERR_FORMAT);
    CHECK(ct_meta_call(c, "s", "tool_search", R"({"group":"nope"})", -1, nullptr, &status) == nullptr);
    CHECK(status == CT_ERR_UNKNOWN);
    CHECK(has(ct_last_error(), "texture.faces"));
    ct_catalog_destroy(c);
}

std::string resolve(ct_catalog* c, const char* args, int32_t* status) {
    return take(ct_resolve_call(c, args, -1, status));
}

void test_resolve_call() {
    ct_catalog* c = sample();
    ct_catalog_seal(c);
    int32_t status = 99;

    // A tool that is not listed is reachable; the arguments come back as given.
    std::string r = resolve(
        c, R"({"name":"model_face_fill","arguments":{"part":"body","face":3.0,"color":[1,2,3,255],"mode":"blend","x":1}})",
        &status);
    CHECK(status == CT_OK);
    CHECK(r == R"({"name":"model_face_fill","arguments":{"part":"body","face":3.0,"color":[1,2,3,255],"mode":"blend","x":1}})");
    // No arguments = {}.
    CHECK(resolve(c, R"({"name":"bone_list"})", &status) == R"({"name":"bone_list","arguments":{}})");
    CHECK(resolve(c, R"({"name":"bone_list","arguments":null})", &status) == R"({"name":"bone_list","arguments":{}})");

    // Mismatches: each is named, and the schema comes with them.
    CHECK(ct_resolve_call(c, R"({"name":"model_face_fill","arguments":{"face":"3","color":[1,2,"x"],"mode":"add"}})", -1,
                          &status) == nullptr);
    CHECK(status == CT_ERR_INVALID);
    const std::string why = ct_last_error();
    CHECK(has(why, "arguments.part is required"));
    CHECK(has(why, "arguments.face: expected integer, got string"));
    CHECK(has(why, "arguments.color: needs at least 4 items, got 3"));
    CHECK(has(why, "arguments.color[2]: expected integer, got string"));
    CHECK(has(why, R"(arguments.mode: "add" is not one of ["replace","blend"])"));
    CHECK(has(why, R"(Input schema: {"type":"object")"));
    CHECK(ct_resolve_call(c, R"({"name":"model_face_fill","arguments":{"part":"b","face":1.5,"color":[1,2,3,4,5]}})", -1,
                          &status) == nullptr);
    CHECK(has(ct_last_error(), "arguments.face: expected integer, got number"));
    CHECK(has(ct_last_error(), "takes at most 4 items, got 5"));

    // Unknown tools suggest near names.
    CHECK(ct_resolve_call(c, R"({"name":"bone_make"})", -1, &status) == nullptr);
    CHECK(status == CT_ERR_UNKNOWN);
    CHECK(has(ct_last_error(), "Unknown tool: bone_make."));
    CHECK(has(ct_last_error(), "bone_create"));
    CHECK(has(ct_last_error(), "tool_search"));

    // The catalog's own tools are not called through tool_call.
    CHECK(ct_resolve_call(c, R"({"name":"tools_enable","arguments":{"groups":["all"]}})", -1, &status) == nullptr);
    CHECK(status == CT_ERR_ARG);

    CHECK(ct_resolve_call(c, "{}", -1, &status) == nullptr);
    CHECK(status == CT_ERR_FORMAT);
    CHECK(ct_resolve_call(c, R"({"name":"bone_list","arguments":[1]})", -1, &status) == nullptr);
    CHECK(status == CT_ERR_FORMAT);
    CHECK(ct_resolve_call(c, "nope", -1, &status) == nullptr);
    CHECK(status == CT_ERR_FORMAT);
    // An explicit length is honoured.
    CHECK(resolve(c, R"({"name":"bone_list"}trailing)", &status).rfind("<null", 0) == 0);
    CHECK(take(ct_resolve_call(c, R"({"name":"bone_list"}trailing)", 20, &status)) ==
          R"({"name":"bone_list","arguments":{}})");
    ct_catalog_destroy(c);
}

void test_schema_keywords() {
    ct_catalog* c = ct_catalog_create();
    ct_catalog_add_group(c, "g", "", 0);
    ct_catalog_add_tool(
        c, "g", "t", "d",
        R"({"type":"object","properties":{"map":{"type":"object","additionalProperties":{"type":"string"}},)"
        R"("either":{"type":["string","number"]},"strict":{"type":"object","properties":{"a":{"type":"boolean"}},)"
        R"("additionalProperties":false},"odd":{"type":"date","pattern":"x"}}})",
        -1);
    ct_catalog_seal(c);
    int32_t status = 0;
    CHECK(resolve(c, R"({"name":"t","arguments":{"map":{"a":"x"},"either":2,"strict":{"a":true},"odd":5}})", &status)
              .rfind("{\"name\":\"t\"", 0) == 0);
    CHECK(ct_resolve_call(c, R"({"name":"t","arguments":{"map":{"a":1},"either":true,"strict":{"b":1}}})", -1,
                          &status) == nullptr);
    CHECK(has(ct_last_error(), "arguments.map.a: expected string, got integer"));
    CHECK(has(ct_last_error(), "arguments.either: expected string or number, got boolean"));
    CHECK(has(ct_last_error(), "arguments.strict.b is not an argument of this tool"));
    ct_catalog_destroy(c);
}

void test_threads() {
    ct_catalog* c = sample();
    ct_catalog_seal(c);
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([c, t] {
            const std::string session = "t" + std::to_string(t % 3);
            for (int i = 0; i < 200; ++i) {
                ct_text_destroy(ct_tools_list(c, session.c_str()));
                ct_text_destroy(ct_meta_call(c, session.c_str(), i % 2 ? "tools_enable" : "tools_disable",
                                             R"({"groups":["all"]})", -1, nullptr, nullptr));
                ct_text_destroy(ct_meta_call(c, session.c_str(), "tool_search", R"({"query":"bone"})", -1, nullptr,
                                             nullptr));
                ct_text_destroy(ct_resolve_call(c, R"({"name":"nope"})", -1, nullptr));
            }
        });
    }
    for (std::thread& t : threads) t.join();
    CHECK(ct_session_count(c) == 3);
    ct_catalog_destroy(c);
}

void test_null_arguments() {
    CHECK(ct_abi_version() == CT_ABI_VERSION);
    CHECK(ct_catalog_add_group(nullptr, "g", "", 0) == CT_ERR_ARG);
    CHECK(ct_catalog_seal(nullptr) == CT_ERR_ARG);
    CHECK(ct_tools_list(nullptr, nullptr) == nullptr);
    CHECK(ct_meta_call(nullptr, nullptr, "tool_catalog", nullptr, 0, nullptr, nullptr) == nullptr);
    CHECK(ct_resolve_call(nullptr, "{}", -1, nullptr) == nullptr);
    CHECK(ct_text_size(nullptr) == 0);
    CHECK(std::strlen(ct_text_data(nullptr)) == 0);
    ct_text_destroy(nullptr);
    ct_catalog_destroy(nullptr);
    ct_catalog* c = ct_catalog_create();
    CHECK(ct_catalog_add_group(c, "", "", 0) == CT_ERR_ARG);
    CHECK(ct_catalog_add_tool(c, "g", "", "d", kNoArgs, -1) == CT_ERR_ARG);
    // An empty catalog still seals to the five catalog tools.
    CHECK(ct_catalog_seal(c) == CT_OK);
    CHECK(ct_catalog_default_tool_count(c) == 5);
    CHECK(count(list(c, nullptr), "{\"name\":\"") == 5);
    ct_catalog_destroy(c);
}

}  // namespace

int main() {
    test_define_and_seal();
    test_list_and_bytes();
    test_enable_disable();
    test_sessions();
    test_search();
    test_resolve_call();
    test_schema_keywords();
    test_threads();
    test_null_arguments();
    if (failures != 0) {
        std::fprintf(stderr, "tool_catalog: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("tool_catalog: ok\n");
    return 0;
}
