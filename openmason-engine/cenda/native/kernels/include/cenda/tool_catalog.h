/* Cenda tool catalog (ct_*, OpenMason #176): progressive disclosure for a tool server (Open Mason's MCP server).
 * Instead of handing a client every tool up front, the server lists a small core set plus the catalog's own five
 * tools, and the model explores and loads the rest: tool_catalog (the groups), tool_search (find tools), tools_enable
 * / tools_disable (change which groups this session lists) and tool_call (call any tool without listing it).
 *
 * The catalog owns everything that decides WHAT a session sees: the groups and their byte cost, the search ranking,
 * the per-session enabled sets, the tools/list text, the five tools' own definitions and results, and the check of a
 * tool_call against the target's input schema. The host (the server process) only registers its tools, routes the
 * five names here, runs the real tools and tells its client when a list changed. Sources src/tool/tool_catalog.cpp;
 * ctest `tool_catalog`.
 *
 * DEFINE, THEN SEAL. ct_catalog_add_group / _add_tool / _add_profile describe the surface in order (the order is the
 * listing order). ct_catalog_seal ends it: it adds the group "catalog" with the five tools and computes the byte
 * costs. Adding after the seal, or using sessions / lists / calls before it, is CT_ERR_STATE.
 *
 * GROUPS. A CT_GROUP_CORE group is always listed. Every other group is listed in a session only once enabled there.
 * A PROFILE is a named set of groups enabled together ("all" is built in: every group).
 *
 * SESSIONS are keyed by the transport's session id (MCP: Mcp-Session-Id). NULL or "" is the shared default session.
 * A session that was never opened is opened on first use with nothing enabled, so a client that kept an id across a
 * server restart keeps working. At most CT_MAX_SESSIONS live at once: opening one more closes the least recently
 * used (never the default one).
 *
 * BYTES. A tool's cost is the size of its tools/list entry, {"name":..,"description":..,"inputSchema":..} with the
 * schema minified; a group's cost is the sum of its tools plus the separating commas. ct_tools_list returns exactly
 * {"tools":[entry,...]}: the catalog group first, then every listed group in definition order.
 *
 * TEXT. Calls that produce JSON return a ct_text the caller destroys (data = UTF-8, NUL-terminated, size without the
 * NUL). NULL on failure: ct_last_error() is then a message written for the model (it names what to call instead),
 * and *out_status (when given) the CT_ERR_* code.
 *
 * THREADING: a catalog is internally locked; any thread may call any function. ct_last_error is per thread and
 * valid until that thread's next ct_* call. No exception crosses this ABI.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CT_ABI_VERSION 1

#define CT_MAX_SESSIONS 256

enum {
    CT_OK = 0,
    CT_ERR_ARG = -1,     /* NULL / empty / malformed argument, duplicate name */
    CT_ERR_STATE = -2,   /* define after the seal, or use before it */
    CT_ERR_FORMAT = -3,  /* JSON that does not parse, or of the wrong shape */
    CT_ERR_UNKNOWN = -4, /* no such group / profile / tool */
    CT_ERR_INVALID = -5  /* tool_call arguments that do not fit the tool's input schema */
};

/* ct_catalog_add_group flags */
enum {
    CT_GROUP_CORE = 1 << 0 /* always listed */
};

/* ct_meta_call *out_flags */
enum {
    CT_CALL_LIST_CHANGED = 1 << 0 /* the session's tools/list changed: tell the client (tools/list_changed) */
};

typedef struct ct_catalog ct_catalog;
typedef struct ct_text ct_text;

int32_t ct_abi_version(void);
/* Why the calling thread's last ct_* call failed ("" after a success). */
const char* ct_last_error(void);

const char* ct_text_data(const ct_text* t);
int64_t ct_text_size(const ct_text* t);
void ct_text_destroy(ct_text* t);

ct_catalog* ct_catalog_create(void);
void ct_catalog_destroy(ct_catalog* c);

/* A group `id` (unique, not "catalog", not a profile name) with a one-line purpose (may be NULL / ""). */
int32_t ct_catalog_add_group(ct_catalog* c, const char* id, const char* summary, int32_t flags);
/* A tool of group `group` (added before). `name` is unique across the catalog; schema_json is its input schema (a
 * JSON object; length < 0 = NUL-terminated). */
int32_t ct_catalog_add_tool(ct_catalog* c, const char* group, const char* name, const char* description,
                            const char* schema_json, int64_t schema_length);
/* A profile: `groups` is a comma-separated list of group ids. Ids that name no group are skipped when the profile
 * is used (a plugin that is not loaded). `name` is unique and no group id. */
int32_t ct_catalog_add_profile(ct_catalog* c, const char* name, const char* summary, const char* groups);
/* Ends the definition (see DEFINE, THEN SEAL). Sealing twice is CT_OK. */
int32_t ct_catalog_seal(ct_catalog* c);

/* Counts over the whole surface, the catalog group included; negative CT_ERR_* on error. */
int32_t ct_catalog_group_count(const ct_catalog* c);
int32_t ct_catalog_tool_count(const ct_catalog* c);
/* Listing cost in bytes of a group (CT_ERR_UNKNOWN for an unknown id); NULL or "" = of every tool. */
int64_t ct_catalog_group_bytes(const ct_catalog* c, const char* group);
/* Number of tools / size in bytes of the tools/list of a fresh session (the catalog + core groups). */
int32_t ct_catalog_default_tool_count(const ct_catalog* c);
int64_t ct_catalog_default_bytes(const ct_catalog* c);
/* 1 when `name` is one of the catalog's own tools (tool_catalog, tool_search, tools_enable, tools_disable,
 * tool_call), else 0. */
int32_t ct_catalog_is_meta(const ct_catalog* c, const char* name);
/* The group id of a tool as a ct_text, NULL (CT_ERR_UNKNOWN) when there is no such tool. */
ct_text* ct_catalog_tool_group(const ct_catalog* c, const char* name);

/* Opens a session. `preset` (may be NULL) is a comma-separated list of group ids / profile names enabled from the
 * start; unknown entries are skipped. Returns 1 when it was created, 0 when it existed (the preset is then ignored). */
int32_t ct_session_open(ct_catalog* c, const char* session, const char* preset);
/* Forgets a session; 1 when it existed. The default session is reset instead. */
int32_t ct_session_close(ct_catalog* c, const char* session);
int32_t ct_session_count(const ct_catalog* c);

/* {"tools":[...]} for a session. */
ct_text* ct_tools_list(ct_catalog* c, const char* session);

/* Runs tool_catalog / tool_search / tools_enable / tools_disable for a session: `name` is the tool, args_json its
 * arguments (NULL = {}; length < 0 = NUL-terminated). Returns the result as JSON text; *out_flags (may be NULL)
 * receives CT_CALL_*. NULL: *out_status CT_ERR_UNKNOWN (not one of those four), CT_ERR_FORMAT / CT_ERR_ARG (bad
 * arguments) or CT_ERR_UNKNOWN (a group that does not exist; the message lists the groups).
 *
 *   tool_catalog  {}                                        -> {groups:[{id, summary, tools, bytes, core, listed}],
 *                                                               profiles:[{name, summary, groups}], listed:{tools,
 *                                                               bytes}, total:{tools, bytes}}
 *   tool_search   {query?, group?, schemas?, limit?}        -> {matches:[{name, group, listed, description,
 *                                                               inputSchema?}], total}
 *                 query words are matched against tool names, group ids and descriptions (best first: more words
 *                 matched, then names over descriptions, then definition order); `group` keeps one group (alone it
 *                 lists the group); limit 1 .. 50, default 8.
 *   tools_enable  {groups:[id | profile, ...]}              -> {enabled:[...], added:[...], tools_added, bytes_added,
 *                                                               list_changed}
 *   tools_disable {groups:[id | profile, ...]}              -> {enabled:[...], removed:[...], list_changed}
 */
ct_text* ct_meta_call(ct_catalog* c, const char* session, const char* name, const char* args_json,
                      int64_t args_length, int32_t* out_flags, int32_t* out_status);

/* Resolves a tool_call {name, arguments?}: checks that the tool exists, is not one of the catalog's own, and that
 * the arguments fit its input schema (type, required, properties, items, enum, minItems / maxItems,
 * additionalProperties; other keywords are ignored). Returns {"name":..,"arguments":{..}} for the host to run.
 * NULL: *out_status CT_ERR_FORMAT (not an object / no name), CT_ERR_UNKNOWN (no such tool; the message suggests
 * near names), CT_ERR_ARG (a catalog tool), CT_ERR_INVALID (the message names each mismatch and carries the
 * schema). */
ct_text* ct_resolve_call(ct_catalog* c, const char* args_json, int64_t args_length, int32_t* out_status);

#ifdef __cplusplus
}
#endif
