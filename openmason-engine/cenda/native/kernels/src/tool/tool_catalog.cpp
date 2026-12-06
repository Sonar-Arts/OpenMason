// Cenda tool catalog (OpenMason #176): the ct_* C ABI - groups, byte costs, per-session enabled sets, the tools/list
// text, search, and the check of a tool_call against the target's input schema. See cenda/tool_catalog.h.
#include "cenda/tool_catalog.h"

#include <yyjson.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct ct_text {
    std::string text;
};

namespace {

thread_local std::string g_error;

constexpr const char* kCatalogGroup = "catalog";
constexpr const char* kDefaultSession = "";
constexpr int32_t kSearchDefaultLimit = 8;
constexpr int32_t kSearchMaxLimit = 50;
constexpr size_t kMaxSchemaErrors = 6;

struct Tool {
    std::string name;
    std::string description;
    std::string schema;  // minified input schema
    std::string entry;   // the tools/list entry
    std::string name_lower;
    std::string description_lower;
    std::vector<std::string> name_words;
    yyjson_doc* schema_doc = nullptr;
    int32_t group = 0;
};

struct Group {
    std::string id;
    std::string id_lower;
    std::string summary;
    std::vector<int32_t> tools;
    int64_t bytes = 0;
    bool core = false;
    bool meta = false;
};

struct Profile {
    std::string name;
    std::string summary;
    std::vector<std::string> groups;
};

struct Session {
    std::vector<char> enabled;  // per group
    uint64_t used = 0;
};

}  // namespace

struct ct_catalog {
    mutable std::mutex mutex;
    std::vector<Group> groups;
    std::vector<Tool> tools;
    std::vector<Profile> profiles;
    std::unordered_map<std::string, int32_t> tool_index;
    std::unordered_map<std::string, int32_t> group_index;
    std::unordered_map<std::string, Session> sessions;
    uint64_t clock = 0;
    int32_t meta_group = -1;
    bool sealed = false;

    ~ct_catalog() {
        for (Tool& t : tools) yyjson_doc_free(t.schema_doc);
    }
};

namespace {

int32_t fail(int32_t code, std::string message) {
    g_error = std::move(message);
    return code;
}

ct_text* fail_text(int32_t code, std::string message, int32_t* out_status) {
    g_error = std::move(message);
    if (out_status != nullptr) *out_status = code;
    return nullptr;
}

void ok() { g_error.clear(); }

bool blank(const char* s) { return s == nullptr || *s == '\0'; }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

bool alnum(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'); }

// Lower-case words: maximal runs of ASCII letters and digits.
std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> out;
    const std::string l = lower(text);
    size_t i = 0;
    while (i < l.size()) {
        while (i < l.size() && !alnum(l[i])) ++i;
        size_t j = i;
        while (j < l.size() && alnum(l[j])) ++j;
        if (j > i) out.emplace_back(l.substr(i, j - i));
        i = j;
    }
    return out;
}

std::vector<std::string> split_list(std::string_view text) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i <= text.size()) {
        size_t j = text.find(',', i);
        if (j == std::string_view::npos) j = text.size();
        size_t a = i;
        size_t b = j;
        while (a < b && (text[a] == ' ' || text[a] == '\t')) ++a;
        while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t')) --b;
        if (b > a) out.emplace_back(text.substr(a, b - a));
        i = j + 1;
    }
    return out;
}

std::string quote(std::string_view s) {
    std::string out = "\"";
    for (char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20) {
                    static const char* hex = "0123456789abcdef";
                    out += "\\u00";
                    out += hex[(static_cast<unsigned char>(ch) >> 4) & 0xF];
                    out += hex[static_cast<unsigned char>(ch) & 0xF];
                } else {
                    out += ch;
                }
        }
    }
    out += '"';
    return out;
}

std::string join(const std::vector<std::string>& items, const char* separator) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i != 0) out += separator;
        out += items[i];
    }
    return out;
}

ct_text* write_text(yyjson_mut_doc* doc, int32_t* out_status) {
    size_t length = 0;
    char* raw = yyjson_mut_write(doc, 0, &length);
    yyjson_mut_doc_free(doc);
    if (raw == nullptr) return fail_text(CT_ERR_FORMAT, "could not write the result", out_status);
    auto* text = new ct_text{std::string(raw, length)};
    std::free(raw);
    ok();
    if (out_status != nullptr) *out_status = CT_OK;
    return text;
}

yyjson_doc* parse(const char* json, int64_t length) {
    if (json == nullptr) return yyjson_read("{}", 2, 0);
    const size_t n = length < 0 ? std::strlen(json) : static_cast<size_t>(length);
    return yyjson_read(json, n, 0);
}

// ---- definition ----------------------------------------------------------------------------------------------

int32_t add_group(ct_catalog& c, const char* id, const char* summary, bool core, bool meta) {
    Group g;
    g.id = id;
    g.id_lower = lower(g.id);
    g.summary = summary != nullptr ? summary : "";
    g.core = core;
    g.meta = meta;
    c.group_index.emplace(g.id, static_cast<int32_t>(c.groups.size()));
    c.groups.push_back(std::move(g));
    return CT_OK;
}

int32_t add_tool(ct_catalog& c, int32_t group, const char* name, const char* description, const char* schema_json,
                 int64_t schema_length) {
    yyjson_doc* doc = parse(schema_json, schema_length);
    if (doc == nullptr || !yyjson_is_obj(yyjson_doc_get_root(doc))) {
        yyjson_doc_free(doc);
        return fail(CT_ERR_FORMAT, std::string("the input schema of '") + name + "' is not a JSON object");
    }
    size_t length = 0;
    char* raw = yyjson_write(doc, 0, &length);
    if (raw == nullptr) {
        yyjson_doc_free(doc);
        return fail(CT_ERR_FORMAT, std::string("the input schema of '") + name + "' cannot be written");
    }
    Tool t;
    t.name = name;
    t.description = description != nullptr ? description : "";
    t.schema.assign(raw, length);
    std::free(raw);
    t.schema_doc = doc;
    t.entry = "{\"name\":" + quote(t.name) + ",\"description\":" + quote(t.description) + ",\"inputSchema\":" +
              t.schema + "}";
    t.name_lower = lower(t.name);
    t.description_lower = lower(t.description);
    t.name_words = words(t.name);
    t.group = group;
    const auto index = static_cast<int32_t>(c.tools.size());
    c.tool_index.emplace(t.name, index);
    c.groups[static_cast<size_t>(group)].tools.push_back(index);
    c.tools.push_back(std::move(t));
    return CT_OK;
}

const Profile* find_profile(const ct_catalog& c, std::string_view name) {
    for (const Profile& p : c.profiles) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

constexpr const char* kCatalogSummary = "Find and load this server's other tools (always listed).";

struct MetaTool {
    const char* name;
    const char* description;
    const char* schema;
};

constexpr MetaTool kMetaTools[] = {
    {"tool_catalog",
     "List this server's tool groups: id, purpose, tool count, byte cost of listing, whether listed in this session; "
     "plus profiles (named sets of groups). Only the core groups are listed up front: reach the others with "
     "tools_enable (lists a group's tools) or tool_search + tool_call (calls one without listing it).",
     R"json({"type":"object","properties":{}})json"},
    {"tool_search",
     "Find tools by words from their name, group or description, best match first; each match gives name, group, "
     "description and whether it is listed. `group` alone lists that group. Pass schemas:true for the input schemas "
     "(needed before tool_call).",
     R"json({"type":"object","properties":{"query":{"type":"string","description":"Words to look for, e.g. \"paint face texture\" or an exact tool name"},"group":{"type":"string","description":"Keep only this group id"},"schemas":{"type":"boolean","description":"Include each match's inputSchema (default false)"},"limit":{"type":"integer","description":"Most matches to return, 1-50 (default 8)"}}})json"},
    {"tools_enable",
     "List more tools in this session: every tool of the given groups (ids or profile names from tool_catalog; "
     "\"all\" = everything). The client is told its tool list changed; if the tools do not appear, call them "
     "through tool_call.",
     R"json({"type":"object","properties":{"groups":{"type":"array","description":"Group ids or profile names","items":{"type":"string"}}},"required":["groups"]})json"},
    {"tools_disable",
     "Stop listing the tools of the given groups (ids or profile names; \"all\" = every enabled group) to free "
     "context. Core groups stay.",
     R"json({"type":"object","properties":{"groups":{"type":"array","description":"Group ids or profile names","items":{"type":"string"}}},"required":["groups"]})json"},
    {"tool_call",
     "Call any tool of this server by name, listed or not; the result is the tool's own. Get the name and input "
     "schema from tool_search first: arguments are checked against that schema.",
     R"json({"type":"object","properties":{"name":{"type":"string","description":"Tool name"},"arguments":{"type":"object","description":"The tool's arguments (its inputSchema)"}},"required":["name"]})json"},
};

int64_t group_bytes(const ct_catalog& c, const Group& g) {
    int64_t bytes = 0;
    for (int32_t t : g.tools) bytes += static_cast<int64_t>(c.tools[static_cast<size_t>(t)].entry.size());
    if (g.tools.size() > 1) bytes += static_cast<int64_t>(g.tools.size() - 1);
    return bytes;
}

// ---- sessions ------------------------------------------------------------------------------------------------

bool listed(const Group& g, const Session& s, size_t index) { return g.core || g.meta || s.enabled[index] != 0; }

// Groups a name stands for: a group id, a profile or "all". False when it names nothing.
bool expand(const ct_catalog& c, std::string_view name, std::vector<int32_t>& out) {
    if (name == "all") {
        for (size_t i = 0; i < c.groups.size(); ++i) out.push_back(static_cast<int32_t>(i));
        return true;
    }
    if (auto it = c.group_index.find(std::string(name)); it != c.group_index.end()) {
        out.push_back(it->second);
        return true;
    }
    if (const Profile* p = find_profile(c, name)) {
        for (const std::string& id : p->groups) {
            if (auto it = c.group_index.find(id); it != c.group_index.end()) out.push_back(it->second);
        }
        return true;
    }
    return false;
}

Session& session_for(ct_catalog& c, const char* id, const char* preset, bool* out_created) {
    const std::string key = blank(id) ? kDefaultSession : id;
    auto it = c.sessions.find(key);
    const bool created = it == c.sessions.end();
    if (created) {
        if (c.sessions.size() >= static_cast<size_t>(CT_MAX_SESSIONS)) {
            auto oldest = c.sessions.end();
            for (auto s = c.sessions.begin(); s != c.sessions.end(); ++s) {
                if (s->first.empty()) continue;
                if (oldest == c.sessions.end() || s->second.used < oldest->second.used) oldest = s;
            }
            if (oldest != c.sessions.end()) c.sessions.erase(oldest);
        }
        Session s;
        s.enabled.assign(c.groups.size(), 0);
        if (!blank(preset)) {
            for (const std::string& name : split_list(preset)) {
                std::vector<int32_t> ids;
                if (!expand(c, name, ids)) continue;
                for (int32_t g : ids) {
                    const Group& group = c.groups[static_cast<size_t>(g)];
                    if (!group.core && !group.meta) s.enabled[static_cast<size_t>(g)] = 1;
                }
            }
        }
        it = c.sessions.emplace(key, std::move(s)).first;
    }
    it->second.used = ++c.clock;
    if (out_created != nullptr) *out_created = created;
    return it->second;
}

std::string tools_list(const ct_catalog& c, const Session* s) {
    std::string out = "{\"tools\":[";
    bool first = true;
    auto append = [&](const Group& g) {
        for (int32_t t : g.tools) {
            if (!first) out += ',';
            first = false;
            out += c.tools[static_cast<size_t>(t)].entry;
        }
    };
    if (c.meta_group >= 0) append(c.groups[static_cast<size_t>(c.meta_group)]);
    for (size_t i = 0; i < c.groups.size(); ++i) {
        const Group& g = c.groups[i];
        if (g.meta) continue;
        if (g.core || (s != nullptr && s->enabled[i] != 0)) append(g);
    }
    out += "]}";
    return out;
}

std::string known_names(const ct_catalog& c) {
    std::vector<std::string> groups;
    for (const Group& g : c.groups) {
        if (!g.meta) groups.push_back(g.id);
    }
    std::vector<std::string> profiles{"all"};
    for (const Profile& p : c.profiles) profiles.push_back(p.name);
    return "Groups: " + join(groups, ", ") + ". Profiles: " + join(profiles, ", ") + ".";
}

// ---- search --------------------------------------------------------------------------------------------------

bool stop_word(const std::string& w) {
    static const char* kStop[] = {"a",  "an", "the", "to", "of", "for", "in",   "on",  "and", "or",
                                  "is", "it", "how", "do", "i",  "my",  "with", "from", "tool", "tools"};
    for (const char* s : kStop) {
        if (w == s) return true;
    }
    return false;
}

// 3 when `word` starts a word of `text`, 1 when it only occurs inside one, 0 when absent.
int32_t text_score(const std::string& text, const std::string& word) {
    int32_t best = 0;
    size_t at = text.find(word);
    while (at != std::string::npos) {
        if (at == 0 || !alnum(text[at - 1])) return 3;
        best = 1;
        at = text.find(word, at + 1);
    }
    return best;
}

int32_t word_score(const Tool& t, const Group& g, const std::string& word) {
    int32_t score = 0;
    if (std::find(t.name_words.begin(), t.name_words.end(), word) != t.name_words.end()) {
        score = 12;
    } else if (t.name_lower.find(word) != std::string::npos) {
        score = 6;
    }
    if (g.id_lower.find(word) != std::string::npos) score = std::max(score, 4);
    return score + text_score(t.description_lower, word);
}

struct Match {
    int32_t tool;
    int32_t matched;
    int32_t score;
};

std::vector<Match> search(const ct_catalog& c, std::string_view query, int32_t only_group) {
    std::vector<std::string> query_words = words(query);
    std::vector<std::string> kept;
    for (const std::string& w : query_words) {
        if (!stop_word(w)) kept.push_back(w);
    }
    if (kept.empty()) kept = query_words;
    const std::string whole = join(query_words, "_");

    std::vector<Match> matches;
    for (size_t i = 0; i < c.tools.size(); ++i) {
        const Tool& t = c.tools[i];
        if (only_group >= 0 && t.group != only_group) continue;
        const Group& g = c.groups[static_cast<size_t>(t.group)];
        Match m{static_cast<int32_t>(i), 0, 0};
        if (kept.empty()) {
            m.matched = 1;  // a group listing
        } else {
            for (const std::string& w : kept) {
                int32_t s = word_score(t, g, w);
                // "textures" also finds "texture".
                if (w.size() > 3 && w.back() == 's') s = std::max(s, word_score(t, g, w.substr(0, w.size() - 1)));
                if (s > 0) {
                    ++m.matched;
                    m.score += s;
                }
            }
            if (t.name_lower == whole) m.score += 100;
        }
        if (m.matched > 0) matches.push_back(m);
    }
    std::stable_sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) {
        if (a.matched != b.matched) return a.matched > b.matched;
        return a.score > b.score;
    });
    return matches;
}

// ---- schema check --------------------------------------------------------------------------------------------

const char* type_name(yyjson_val* v) {
    if (yyjson_is_obj(v)) return "object";
    if (yyjson_is_arr(v)) return "array";
    if (yyjson_is_str(v)) return "string";
    if (yyjson_is_bool(v)) return "boolean";
    if (yyjson_is_null(v)) return "null";
    if (yyjson_is_int(v)) return "integer";
    if (yyjson_is_num(v)) return "number";
    return "unknown";
}

bool is_type(yyjson_val* v, const char* type) {
    if (std::strcmp(type, "object") == 0) return yyjson_is_obj(v);
    if (std::strcmp(type, "array") == 0) return yyjson_is_arr(v);
    if (std::strcmp(type, "string") == 0) return yyjson_is_str(v);
    if (std::strcmp(type, "boolean") == 0) return yyjson_is_bool(v);
    if (std::strcmp(type, "null") == 0) return yyjson_is_null(v);
    if (std::strcmp(type, "number") == 0) return yyjson_is_num(v);
    if (std::strcmp(type, "integer") == 0) {
        if (yyjson_is_int(v)) return true;
        if (!yyjson_is_real(v)) return false;
        const double d = yyjson_get_real(v);
        return std::isfinite(d) && std::floor(d) == d;
    }
    return true;  // a type this check does not know: not its call
}

std::string value_text(yyjson_val* v) {
    size_t length = 0;
    char* raw = yyjson_val_write(v, 0, &length);
    if (raw == nullptr) return "?";
    std::string out(raw, length);
    std::free(raw);
    return out;
}

void check(yyjson_val* value, yyjson_val* schema, const std::string& path, std::vector<std::string>& errors) {
    if (errors.size() >= kMaxSchemaErrors || !yyjson_is_obj(schema)) return;

    if (yyjson_val* type = yyjson_obj_get(schema, "type")) {
        bool fits = true;
        std::string wanted;
        if (yyjson_is_str(type)) {
            fits = is_type(value, yyjson_get_str(type));
            wanted = yyjson_get_str(type);
        } else if (yyjson_is_arr(type)) {
            fits = false;
            size_t i = 0;
            size_t n = 0;
            yyjson_val* item = nullptr;
            yyjson_arr_foreach(type, i, n, item) {
                if (!yyjson_is_str(item)) continue;
                if (!wanted.empty()) wanted += " or ";
                wanted += yyjson_get_str(item);
                if (is_type(value, yyjson_get_str(item))) fits = true;
            }
        }
        if (!fits) {
            errors.push_back(path + ": expected " + wanted + ", got " + type_name(value));
            return;
        }
    }

    if (yyjson_val* allowed = yyjson_obj_get(schema, "enum"); yyjson_is_arr(allowed)) {
        bool found = false;
        size_t i = 0;
        size_t n = 0;
        yyjson_val* item = nullptr;
        yyjson_arr_foreach(allowed, i, n, item) {
            if (yyjson_equals(item, value)) found = true;
        }
        if (!found) {
            errors.push_back(path + ": " + value_text(value) + " is not one of " + value_text(allowed));
            return;
        }
    }

    if (yyjson_is_obj(value)) {
        yyjson_val* properties = yyjson_obj_get(schema, "properties");
        if (yyjson_val* required = yyjson_obj_get(schema, "required"); yyjson_is_arr(required)) {
            size_t i = 0;
            size_t n = 0;
            yyjson_val* item = nullptr;
            yyjson_arr_foreach(required, i, n, item) {
                if (yyjson_is_str(item) && yyjson_obj_get(value, yyjson_get_str(item)) == nullptr) {
                    errors.push_back(path + "." + yyjson_get_str(item) + " is required");
                }
            }
        }
        yyjson_val* additional = yyjson_obj_get(schema, "additionalProperties");
        size_t i = 0;
        size_t n = 0;
        yyjson_val* key = nullptr;
        yyjson_val* member = nullptr;
        yyjson_obj_foreach(value, i, n, key, member) {
            const std::string member_path = path + "." + yyjson_get_str(key);
            yyjson_val* sub = yyjson_is_obj(properties) ? yyjson_obj_getn(properties, yyjson_get_str(key),
                                                                          yyjson_get_len(key))
                                                        : nullptr;
            if (sub != nullptr) {
                check(member, sub, member_path, errors);
            } else if (yyjson_is_obj(additional)) {
                check(member, additional, member_path, errors);
            } else if (yyjson_is_false(additional)) {
                errors.push_back(member_path + " is not an argument of this tool");
            }
        }
    } else if (yyjson_is_arr(value)) {
        const size_t count = yyjson_arr_size(value);
        if (yyjson_val* min = yyjson_obj_get(schema, "minItems");
            yyjson_is_int(min) && count < static_cast<size_t>(yyjson_get_uint(min))) {
            errors.push_back(path + ": needs at least " + std::to_string(yyjson_get_uint(min)) + " items, got " +
                             std::to_string(count));
        }
        if (yyjson_val* max = yyjson_obj_get(schema, "maxItems");
            yyjson_is_int(max) && count > static_cast<size_t>(yyjson_get_uint(max))) {
            errors.push_back(path + ": takes at most " + std::to_string(yyjson_get_uint(max)) + " items, got " +
                             std::to_string(count));
        }
        if (yyjson_val* items = yyjson_obj_get(schema, "items"); yyjson_is_obj(items)) {
            size_t i = 0;
            size_t n = 0;
            yyjson_val* item = nullptr;
            yyjson_arr_foreach(value, i, n, item) {
                check(item, items, path + "[" + std::to_string(i) + "]", errors);
            }
        }
    }
}

// ---- the catalog's own tools ---------------------------------------------------------------------------------

yyjson_mut_val* str(yyjson_mut_doc* doc, const std::string& s) { return yyjson_mut_strncpy(doc, s.data(), s.size()); }

void put(yyjson_mut_doc* doc, yyjson_mut_val* obj, const char* key, yyjson_mut_val* value) {
    yyjson_mut_obj_add_val(doc, obj, key, value);
}

ct_text* call_catalog(ct_catalog& c, const Session& s) {
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);

    yyjson_mut_val* groups = yyjson_mut_arr(doc);
    int64_t listed_tools = 0;
    int64_t total_tools = 0;
    for (size_t i = 0; i < c.groups.size(); ++i) {
        const Group& g = c.groups[i];
        const bool on = listed(g, s, i);
        yyjson_mut_val* o = yyjson_mut_obj(doc);
        put(doc, o, "id", str(doc, g.id));
        put(doc, o, "summary", str(doc, g.summary));
        put(doc, o, "tools", yyjson_mut_uint(doc, g.tools.size()));
        put(doc, o, "bytes", yyjson_mut_sint(doc, g.bytes));
        put(doc, o, "core", yyjson_mut_bool(doc, g.core || g.meta));
        put(doc, o, "listed", yyjson_mut_bool(doc, on));
        yyjson_mut_arr_append(groups, o);
        total_tools += static_cast<int64_t>(g.tools.size());
        if (on) listed_tools += static_cast<int64_t>(g.tools.size());
    }
    put(doc, root, "groups", groups);

    yyjson_mut_val* profiles = yyjson_mut_arr(doc);
    {
        yyjson_mut_val* o = yyjson_mut_obj(doc);
        put(doc, o, "name", yyjson_mut_str(doc, "all"));
        put(doc, o, "summary", yyjson_mut_str(doc, "Every group: the whole surface."));
        yyjson_mut_arr_append(profiles, o);
    }
    for (const Profile& p : c.profiles) {
        yyjson_mut_val* o = yyjson_mut_obj(doc);
        put(doc, o, "name", str(doc, p.name));
        put(doc, o, "summary", str(doc, p.summary));
        yyjson_mut_val* ids = yyjson_mut_arr(doc);
        for (const std::string& id : p.groups) {
            if (c.group_index.count(id) != 0) yyjson_mut_arr_append(ids, str(doc, id));
        }
        put(doc, o, "groups", ids);
        yyjson_mut_arr_append(profiles, o);
    }
    put(doc, root, "profiles", profiles);

    yyjson_mut_val* now = yyjson_mut_obj(doc);
    put(doc, now, "tools", yyjson_mut_sint(doc, listed_tools));
    put(doc, now, "bytes", yyjson_mut_uint(doc, tools_list(c, &s).size()));
    put(doc, root, "listed", now);
    yyjson_mut_val* total = yyjson_mut_obj(doc);
    put(doc, total, "tools", yyjson_mut_sint(doc, total_tools));
    int64_t all_bytes = 0;
    for (const Tool& t : c.tools) all_bytes += static_cast<int64_t>(t.entry.size());
    put(doc, total, "bytes", yyjson_mut_sint(doc, all_bytes + static_cast<int64_t>(c.tools.size()) - 1));
    put(doc, root, "total", total);
    return write_text(doc, nullptr);
}

ct_text* call_search(ct_catalog& c, const Session& s, yyjson_val* args, int32_t* out_status) {
    yyjson_val* query_val = yyjson_obj_get(args, "query");
    yyjson_val* group_val = yyjson_obj_get(args, "group");
    if (query_val != nullptr && !yyjson_is_str(query_val)) {
        return fail_text(CT_ERR_FORMAT, "tool_search: query must be a string", out_status);
    }
    if (group_val != nullptr && !yyjson_is_str(group_val)) {
        return fail_text(CT_ERR_FORMAT, "tool_search: group must be a string (a group id from tool_catalog)",
                         out_status);
    }
    const std::string query = query_val != nullptr ? yyjson_get_str(query_val) : "";
    int32_t only_group = -1;
    if (group_val != nullptr && yyjson_get_len(group_val) != 0) {
        auto it = c.group_index.find(yyjson_get_str(group_val));
        if (it == c.group_index.end()) {
            return fail_text(CT_ERR_UNKNOWN,
                             std::string("tool_search: no group '") + yyjson_get_str(group_val) + "'. " +
                                 known_names(c),
                             out_status);
        }
        only_group = it->second;
    }
    if (words(query).empty() && only_group < 0) {
        return fail_text(CT_ERR_ARG, "tool_search: give a query (words to look for) or a group (see tool_catalog)",
                         out_status);
    }
    const bool schemas = yyjson_is_true(yyjson_obj_get(args, "schemas"));
    int32_t limit = words(query).empty() ? kSearchMaxLimit : kSearchDefaultLimit;
    if (yyjson_val* limit_val = yyjson_obj_get(args, "limit"); yyjson_is_num(limit_val)) {
        const double wanted = yyjson_get_num(limit_val);
        limit = wanted < 1.0 ? 1 : wanted > kSearchMaxLimit ? kSearchMaxLimit : static_cast<int32_t>(wanted);
    }

    const std::vector<Match> matches = search(c, query, only_group);
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_val* out = yyjson_mut_arr(doc);
    const size_t shown = std::min(matches.size(), static_cast<size_t>(limit));
    for (size_t i = 0; i < shown; ++i) {
        const Tool& t = c.tools[static_cast<size_t>(matches[i].tool)];
        const auto group = static_cast<size_t>(t.group);
        yyjson_mut_val* o = yyjson_mut_obj(doc);
        put(doc, o, "name", str(doc, t.name));
        put(doc, o, "group", str(doc, c.groups[group].id));
        put(doc, o, "listed", yyjson_mut_bool(doc, listed(c.groups[group], s, group)));
        put(doc, o, "description", str(doc, t.description));
        if (schemas) put(doc, o, "inputSchema", yyjson_mut_rawncpy(doc, t.schema.data(), t.schema.size()));
        yyjson_mut_arr_append(out, o);
    }
    put(doc, root, "matches", out);
    put(doc, root, "total", yyjson_mut_uint(doc, matches.size()));
    if (matches.empty()) {
        put(doc, root, "hint", yyjson_mut_str(doc, "No tool matched: try other words, or tool_catalog for the groups."));
    }
    return write_text(doc, out_status);
}

ct_text* call_enable(ct_catalog& c, Session& s, yyjson_val* args, bool enable, int32_t* out_flags,
                     int32_t* out_status) {
    const char* tool = enable ? "tools_enable" : "tools_disable";
    yyjson_val* names = yyjson_obj_get(args, "groups");
    std::vector<std::string> wanted;
    if (yyjson_is_str(names)) {
        wanted = split_list(yyjson_get_str(names));
    } else if (yyjson_is_arr(names)) {
        size_t i = 0;
        size_t n = 0;
        yyjson_val* item = nullptr;
        yyjson_arr_foreach(names, i, n, item) {
            if (!yyjson_is_str(item)) {
                return fail_text(CT_ERR_FORMAT, std::string(tool) + ": groups must be an array of strings",
                                 out_status);
            }
            wanted.emplace_back(yyjson_get_str(item));
        }
    }
    if (wanted.empty()) {
        return fail_text(CT_ERR_ARG, std::string(tool) + ": groups is required. " + known_names(c), out_status);
    }
    std::vector<int32_t> ids;
    for (const std::string& name : wanted) {
        if (!expand(c, name, ids)) {
            return fail_text(CT_ERR_UNKNOWN, std::string(tool) + ": no group or profile '" + name + "'. " +
                                                 known_names(c),
                             out_status);
        }
    }

    std::vector<int32_t> changed;
    for (int32_t id : ids) {
        const auto index = static_cast<size_t>(id);
        const Group& g = c.groups[index];
        if (g.core || g.meta) continue;
        if ((s.enabled[index] != 0) == enable) continue;
        s.enabled[index] = enable ? 1 : 0;
        changed.push_back(id);
    }
    std::sort(changed.begin(), changed.end());

    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_val* enabled = yyjson_mut_arr(doc);
    for (size_t i = 0; i < c.groups.size(); ++i) {
        if (s.enabled[i] != 0) yyjson_mut_arr_append(enabled, str(doc, c.groups[i].id));
    }
    put(doc, root, "enabled", enabled);
    yyjson_mut_val* delta = yyjson_mut_arr(doc);
    int64_t tools = 0;
    int64_t bytes = 0;
    for (int32_t id : changed) {
        const Group& g = c.groups[static_cast<size_t>(id)];
        yyjson_mut_arr_append(delta, str(doc, g.id));
        tools += static_cast<int64_t>(g.tools.size());
        bytes += g.bytes + 1;
    }
    put(doc, root, enable ? "added" : "removed", delta);
    if (enable) {
        put(doc, root, "tools_added", yyjson_mut_sint(doc, tools));
        put(doc, root, "bytes_added", yyjson_mut_sint(doc, bytes));
    }
    put(doc, root, "list_changed", yyjson_mut_bool(doc, !changed.empty()));
    if (enable && !changed.empty()) {
        put(doc, root, "note",
            yyjson_mut_str(doc, "Your client was told to re-read its tool list. If the tools do not appear, call "
                                "them with tool_call."));
    }
    if (out_flags != nullptr && !changed.empty()) *out_flags |= CT_CALL_LIST_CHANGED;
    return write_text(doc, out_status);
}

}  // namespace

extern "C" {

int32_t ct_abi_version(void) { return CT_ABI_VERSION; }

const char* ct_last_error(void) { return g_error.c_str(); }

const char* ct_text_data(const ct_text* t) { return t != nullptr ? t->text.c_str() : ""; }

int64_t ct_text_size(const ct_text* t) { return t != nullptr ? static_cast<int64_t>(t->text.size()) : 0; }

void ct_text_destroy(ct_text* t) { delete t; }

ct_catalog* ct_catalog_create(void) {
    try {
        ok();
        return new ct_catalog();
    } catch (...) {
        g_error = "out of memory";
        return nullptr;
    }
}

void ct_catalog_destroy(ct_catalog* c) { delete c; }

int32_t ct_catalog_add_group(ct_catalog* c, const char* id, const char* summary, int32_t flags) try {
    if (c == nullptr || blank(id)) return fail(CT_ERR_ARG, "a group needs a catalog and an id");
    if ((flags & ~CT_GROUP_CORE) != 0) return fail(CT_ERR_ARG, "unknown group flags");
    std::lock_guard lock(c->mutex);
    if (c->sealed) return fail(CT_ERR_STATE, "the catalog is sealed");
    if (std::strcmp(id, kCatalogGroup) == 0 || std::strcmp(id, "all") == 0 || std::strchr(id, ',') != nullptr) {
        return fail(CT_ERR_ARG, std::string("'") + id + "' cannot be a group id");
    }
    if (c->group_index.count(id) != 0 || find_profile(*c, id) != nullptr) {
        return fail(CT_ERR_ARG, std::string("duplicate group or profile '") + id + "'");
    }
    ok();
    return add_group(*c, id, summary, (flags & CT_GROUP_CORE) != 0, false);
} catch (...) {
    return fail(CT_ERR_ARG, "out of memory");
}

int32_t ct_catalog_add_tool(ct_catalog* c, const char* group, const char* name, const char* description,
                            const char* schema_json, int64_t schema_length) try {
    if (c == nullptr || blank(group) || blank(name)) return fail(CT_ERR_ARG, "a tool needs a catalog, a group and a name");
    std::lock_guard lock(c->mutex);
    if (c->sealed) return fail(CT_ERR_STATE, "the catalog is sealed");
    auto it = c->group_index.find(group);
    if (it == c->group_index.end()) return fail(CT_ERR_UNKNOWN, std::string("no group '") + group + "'");
    if (c->tool_index.count(name) != 0) return fail(CT_ERR_ARG, std::string("duplicate tool '") + name + "'");
    for (const MetaTool& m : kMetaTools) {
        if (std::strcmp(m.name, name) == 0) {
            return fail(CT_ERR_ARG, std::string("'") + name + "' is one of the catalog's own tools");
        }
    }
    ok();
    return add_tool(*c, it->second, name, description, schema_json, schema_length);
} catch (...) {
    return fail(CT_ERR_ARG, "out of memory");
}

int32_t ct_catalog_add_profile(ct_catalog* c, const char* name, const char* summary, const char* groups) try {
    if (c == nullptr || blank(name)) return fail(CT_ERR_ARG, "a profile needs a catalog and a name");
    std::lock_guard lock(c->mutex);
    if (c->sealed) return fail(CT_ERR_STATE, "the catalog is sealed");
    if (std::strcmp(name, "all") == 0 || std::strcmp(name, kCatalogGroup) == 0 || std::strchr(name, ',') != nullptr) {
        return fail(CT_ERR_ARG, std::string("'") + name + "' cannot be a profile name");
    }
    if (c->group_index.count(name) != 0 || find_profile(*c, name) != nullptr) {
        return fail(CT_ERR_ARG, std::string("duplicate group or profile '") + name + "'");
    }
    Profile p;
    p.name = name;
    p.summary = summary != nullptr ? summary : "";
    p.groups = split_list(groups != nullptr ? groups : "");
    c->profiles.push_back(std::move(p));
    ok();
    return CT_OK;
} catch (...) {
    return fail(CT_ERR_ARG, "out of memory");
}

int32_t ct_catalog_seal(ct_catalog* c) try {
    if (c == nullptr) return fail(CT_ERR_ARG, "no catalog");
    std::lock_guard lock(c->mutex);
    ok();
    if (c->sealed) return CT_OK;
    c->meta_group = static_cast<int32_t>(c->groups.size());
    add_group(*c, kCatalogGroup, kCatalogSummary, true, true);
    for (const MetaTool& m : kMetaTools) {
        const int32_t rc = add_tool(*c, c->meta_group, m.name, m.description, m.schema, -1);
        if (rc != CT_OK) return rc;
    }
    for (Group& g : c->groups) {
        g.bytes = group_bytes(*c, g);
        if (g.summary.empty()) {
            // No purpose given: the first tool names say what the group is about.
            for (size_t i = 0; i < g.tools.size() && i < 4; ++i) {
                if (i != 0) g.summary += ", ";
                g.summary += c->tools[static_cast<size_t>(g.tools[i])].name;
            }
            if (g.tools.size() > 4) g.summary += ", ...";
        }
    }
    c->sealed = true;
    return CT_OK;
} catch (...) {
    return fail(CT_ERR_ARG, "out of memory");
}

int32_t ct_catalog_group_count(const ct_catalog* c) {
    if (c == nullptr) return fail(CT_ERR_ARG, "no catalog");
    std::lock_guard lock(c->mutex);
    ok();
    return static_cast<int32_t>(c->groups.size());
}

int32_t ct_catalog_tool_count(const ct_catalog* c) {
    if (c == nullptr) return fail(CT_ERR_ARG, "no catalog");
    std::lock_guard lock(c->mutex);
    ok();
    return static_cast<int32_t>(c->tools.size());
}

int64_t ct_catalog_group_bytes(const ct_catalog* c, const char* group) {
    if (c == nullptr) return fail(CT_ERR_ARG, "no catalog");
    std::lock_guard lock(c->mutex);
    if (!c->sealed) return fail(CT_ERR_STATE, "the catalog is not sealed");
    if (blank(group)) {
        int64_t bytes = 0;
        for (const Tool& t : c->tools) bytes += static_cast<int64_t>(t.entry.size());
        ok();
        return bytes + static_cast<int64_t>(c->tools.size()) - 1;
    }
    auto it = c->group_index.find(group);
    if (it == c->group_index.end()) return fail(CT_ERR_UNKNOWN, std::string("no group '") + group + "'");
    ok();
    return c->groups[static_cast<size_t>(it->second)].bytes;
}

int32_t ct_catalog_default_tool_count(const ct_catalog* c) {
    if (c == nullptr) return fail(CT_ERR_ARG, "no catalog");
    std::lock_guard lock(c->mutex);
    if (!c->sealed) return fail(CT_ERR_STATE, "the catalog is not sealed");
    size_t count = 0;
    for (const Group& g : c->groups) {
        if (g.core || g.meta) count += g.tools.size();
    }
    ok();
    return static_cast<int32_t>(count);
}

int64_t ct_catalog_default_bytes(const ct_catalog* c) try {
    if (c == nullptr) return fail(CT_ERR_ARG, "no catalog");
    std::lock_guard lock(c->mutex);
    if (!c->sealed) return fail(CT_ERR_STATE, "the catalog is not sealed");
    ok();
    return static_cast<int64_t>(tools_list(*c, nullptr).size());
} catch (...) {
    return fail(CT_ERR_ARG, "out of memory");
}

int32_t ct_catalog_is_meta(const ct_catalog* c, const char* name) {
    if (c == nullptr || name == nullptr) return 0;
    for (const MetaTool& m : kMetaTools) {
        if (std::strcmp(m.name, name) == 0) return 1;
    }
    return 0;
}

ct_text* ct_catalog_tool_group(const ct_catalog* c, const char* name) try {
    if (c == nullptr || blank(name)) return fail_text(CT_ERR_ARG, "no catalog or name", nullptr);
    std::lock_guard lock(c->mutex);
    auto it = c->tool_index.find(name);
    if (it == c->tool_index.end()) return fail_text(CT_ERR_UNKNOWN, std::string("no tool '") + name + "'", nullptr);
    ok();
    return new ct_text{c->groups[static_cast<size_t>(c->tools[static_cast<size_t>(it->second)].group)].id};
} catch (...) {
    return fail_text(CT_ERR_ARG, "out of memory", nullptr);
}

int32_t ct_session_open(ct_catalog* c, const char* session, const char* preset) try {
    if (c == nullptr) return fail(CT_ERR_ARG, "no catalog");
    std::lock_guard lock(c->mutex);
    if (!c->sealed) return fail(CT_ERR_STATE, "the catalog is not sealed");
    bool created = false;
    session_for(*c, session, preset, &created);
    ok();
    return created ? 1 : 0;
} catch (...) {
    return fail(CT_ERR_ARG, "out of memory");
}

int32_t ct_session_close(ct_catalog* c, const char* session) {
    if (c == nullptr) return fail(CT_ERR_ARG, "no catalog");
    std::lock_guard lock(c->mutex);
    ok();
    return c->sessions.erase(blank(session) ? kDefaultSession : session) != 0 ? 1 : 0;
}

int32_t ct_session_count(const ct_catalog* c) {
    if (c == nullptr) return fail(CT_ERR_ARG, "no catalog");
    std::lock_guard lock(c->mutex);
    ok();
    return static_cast<int32_t>(c->sessions.size());
}

ct_text* ct_tools_list(ct_catalog* c, const char* session) try {
    if (c == nullptr) return fail_text(CT_ERR_ARG, "no catalog", nullptr);
    std::lock_guard lock(c->mutex);
    if (!c->sealed) return fail_text(CT_ERR_STATE, "the catalog is not sealed", nullptr);
    const Session& s = session_for(*c, session, nullptr, nullptr);
    ok();
    return new ct_text{tools_list(*c, &s)};
} catch (...) {
    return fail_text(CT_ERR_ARG, "out of memory", nullptr);
}

ct_text* ct_meta_call(ct_catalog* c, const char* session, const char* name, const char* args_json,
                      int64_t args_length, int32_t* out_flags, int32_t* out_status) try {
    if (out_flags != nullptr) *out_flags = 0;
    if (c == nullptr || blank(name)) return fail_text(CT_ERR_ARG, "no catalog or tool name", out_status);
    yyjson_doc* doc = parse(args_json, args_length);
    yyjson_val* args = doc != nullptr ? yyjson_doc_get_root(doc) : nullptr;
    if (!yyjson_is_obj(args)) {
        yyjson_doc_free(doc);
        return fail_text(CT_ERR_FORMAT, std::string(name) + ": the arguments must be a JSON object", out_status);
    }
    ct_text* result = nullptr;
    {
        std::lock_guard lock(c->mutex);
        if (!c->sealed) {
            yyjson_doc_free(doc);
            return fail_text(CT_ERR_STATE, "the catalog is not sealed", out_status);
        }
        Session& s = session_for(*c, session, nullptr, nullptr);
        if (std::strcmp(name, "tool_catalog") == 0) {
            result = call_catalog(*c, s);
            if (out_status != nullptr) *out_status = CT_OK;
        } else if (std::strcmp(name, "tool_search") == 0) {
            result = call_search(*c, s, args, out_status);
        } else if (std::strcmp(name, "tools_enable") == 0) {
            result = call_enable(*c, s, args, true, out_flags, out_status);
        } else if (std::strcmp(name, "tools_disable") == 0) {
            result = call_enable(*c, s, args, false, out_flags, out_status);
        } else {
            result = fail_text(CT_ERR_UNKNOWN, std::string("'") + name + "' is not a catalog tool", out_status);
        }
    }
    yyjson_doc_free(doc);
    return result;
} catch (...) {
    return fail_text(CT_ERR_ARG, "out of memory", out_status);
}

ct_text* ct_resolve_call(ct_catalog* c, const char* args_json, int64_t args_length, int32_t* out_status) try {
    if (c == nullptr) return fail_text(CT_ERR_ARG, "no catalog", out_status);
    yyjson_doc* doc = parse(args_json, args_length);
    yyjson_val* args = doc != nullptr ? yyjson_doc_get_root(doc) : nullptr;
    yyjson_val* name_val = yyjson_is_obj(args) ? yyjson_obj_get(args, "name") : nullptr;
    if (!yyjson_is_str(name_val) || yyjson_get_len(name_val) == 0) {
        yyjson_doc_free(doc);
        return fail_text(CT_ERR_FORMAT, "tool_call needs {name, arguments}: name is the tool to call (find it with "
                                        "tool_search)",
                         out_status);
    }
    const std::string name = yyjson_get_str(name_val);
    yyjson_val* arguments = yyjson_obj_get(args, "arguments");
    if (arguments != nullptr && !yyjson_is_obj(arguments) && !yyjson_is_null(arguments)) {
        yyjson_doc_free(doc);
        return fail_text(CT_ERR_FORMAT, "tool_call " + name + ": arguments must be a JSON object", out_status);
    }

    std::lock_guard lock(c->mutex);
    if (!c->sealed) {
        yyjson_doc_free(doc);
        return fail_text(CT_ERR_STATE, "the catalog is not sealed", out_status);
    }
    auto it = c->tool_index.find(name);
    if (it == c->tool_index.end()) {
        std::string message = "Unknown tool: " + name + ".";
        const std::vector<Match> near = search(*c, name, -1);
        if (!near.empty()) {
            message += " Close names:";
            for (size_t i = 0; i < near.size() && i < 5; ++i) {
                message += (i == 0 ? " " : ", ") + c->tools[static_cast<size_t>(near[i].tool)].name;
            }
            message += ".";
        }
        message += " Find tools with tool_search.";
        yyjson_doc_free(doc);
        return fail_text(CT_ERR_UNKNOWN, std::move(message), out_status);
    }
    const Tool& tool = c->tools[static_cast<size_t>(it->second)];
    if (c->groups[static_cast<size_t>(tool.group)].meta) {
        yyjson_doc_free(doc);
        return fail_text(CT_ERR_ARG, "tool_call: " + name + " is always listed; call it directly", out_status);
    }

    yyjson_doc* empty = nullptr;
    if (arguments == nullptr || yyjson_is_null(arguments)) {
        empty = yyjson_read("{}", 2, 0);
        arguments = yyjson_doc_get_root(empty);
    }
    std::vector<std::string> errors;
    check(arguments, yyjson_doc_get_root(tool.schema_doc), "arguments", errors);
    if (!errors.empty()) {
        std::string message = "tool_call " + name + ": " + join(errors, "; ") + ". Input schema: " + tool.schema;
        yyjson_doc_free(empty);
        yyjson_doc_free(doc);
        return fail_text(CT_ERR_INVALID, std::move(message), out_status);
    }

    yyjson_mut_doc* out = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val* root = yyjson_mut_obj(out);
    yyjson_mut_doc_set_root(out, root);
    put(out, root, "name", str(out, name));
    put(out, root, "arguments", yyjson_val_mut_copy(out, arguments));
    ct_text* result = write_text(out, out_status);
    yyjson_doc_free(empty);
    yyjson_doc_free(doc);
    return result;
} catch (...) {
    return fail_text(CT_ERR_ARG, "out of memory", out_status);
}

}  // extern "C"
