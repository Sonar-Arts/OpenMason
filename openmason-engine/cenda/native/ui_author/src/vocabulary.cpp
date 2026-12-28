#include "vocabulary.hpp"

#include "style.hpp"

#include <algorithm>
#include <mutex>
#include <set>
#include <shared_mutex>

namespace mason::ui::author {

namespace {

bool lower(char c) { return c >= 'a' && c <= 'z'; }
bool upper(char c) { return c >= 'A' && c <= 'Z'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool word_char(char c) { return lower(c) || upper(c) || digit(c) || c == '_'; }
bool id_char(char c) { return lower(c) || digit(c) || c == '_' || c == '-'; }
bool id_or_dot(char c) { return id_char(c) || c == '.'; }

// Splits at every `separator` and asks `ok` about each piece; at most `max` of them.
template <typename Fn>
bool pieces(std::string_view s, char separator, std::size_t max, Fn&& ok) {
    for (std::size_t n = 1;; n++) {
        const std::size_t end = s.find(separator);
        if (n > max || !ok(s.substr(0, end))) return false;
        if (end == std::string_view::npos) return true;
        s.remove_prefix(end + 1);
    }
}

bool logical_segment(std::string_view s) {
    return !s.empty() && s.size() <= 64 && id_char(s.front()) && id_char(s.back()) && std::ranges::all_of(s, id_or_dot);
}

}  // namespace

bool is_logical_id(std::string_view s) {
    const std::size_t colon = s.find(':');
    return colon != std::string_view::npos && logical_segment(s.substr(0, colon)) && pieces(s.substr(colon + 1), '/', 16, logical_segment);
}

bool is_local_id(std::string_view s) {
    return !s.empty() && s.size() <= 64 && word_char(s[0]) && !digit(s[0]) && std::ranges::all_of(s, [](char c) { return word_char(c) || c == '-'; });
}

bool is_part_id(std::string_view s) {
    return pieces(s, '/', 8, [](std::string_view p) { return !p.empty() && p.size() <= 64 && std::ranges::all_of(p, id_char); });
}

bool is_widget_type(std::string_view s) {
    if (const std::size_t colon = s.find(':'); colon != std::string_view::npos) {
        if (colon == 0 || colon > 64 || !std::ranges::all_of(s.substr(0, colon), id_or_dot)) return false;
        s.remove_prefix(colon + 1);
    }
    return !s.empty() && s.size() <= 64 && upper(s[0]) && std::ranges::all_of(s, [](char c) { return word_char(c) && c != '_'; });
}

bool is_node_kind(std::string_view s) {
    const std::size_t colon = s.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon > 64) return false;
    const std::string_view name = s.substr(colon + 1);
    return std::ranges::all_of(s.substr(0, colon), id_or_dot) && !name.empty() && name.size() <= 128 && std::ranges::all_of(name, id_or_dot);
}

bool is_sha256(std::string_view s) {
    return s.size() == 64 && std::ranges::all_of(s, [](char c) { return digit(c) || (c >= 'a' && c <= 'f'); });
}

bool is_data_path(std::string_view s) {
    if (s.size() > 512 || s.empty()) return false;
    if (s == ".") return true;
    std::size_t i = s[0] == '.' ? 1 : 0;
    const auto name = [&] {
        const std::size_t from = i;
        if (i < s.size() && word_char(s[i]) && !digit(s[i])) while (i < s.size() && word_char(s[i])) i++;
        return i > from;
    };
    if (!name()) return false;
    while (i < s.size()) {
        if (s[i] == '.') {
            i++;
            if (!name()) return false;
        } else if (s[i] == '[') {
            const std::size_t from = ++i;
            while (i < s.size() && digit(s[i])) i++;
            const std::size_t count = i - from;
            if (count == 0 || count > 9 || (count > 1 && s[from] == '0') || i == s.size() || s[i] != ']') return false;
            i++;
        } else {
            return false;
        }
    }
    return true;
}

bool is_override_target(std::string_view s) { return pieces(s, '/', 16, is_local_id); }

std::string target_problem(std::string_view target) {
    const std::size_t colon = target.find(':');
    if (colon == std::string_view::npos) return "expected prop:, style: or class: prefix";
    const std::string kind(target.substr(0, colon)), name(target.substr(colon + 1));
    const std::string_view what = kind == "prop" ? "property" : kind == "class" ? "class" : kind == "style" ? "style property" : "";
    if (what.empty()) return "unknown target kind '" + kind + "'";
    return is_identifier(name) ? "" : "invalid " + std::string(what) + " name '" + name + "'";
}

std::optional<SpriteRef> parse_sprite_ref(std::string_view value) {
    const std::size_t hash = value.find('#');
    if (hash == std::string_view::npos || hash == 0) return std::nullopt;
    const std::string_view sheet = value.substr(0, hash), name = value.substr(hash + 1);
    if (!is_logical_id(sheet) || !is_local_id(name)) return std::nullopt;
    return SpriteRef{std::string(sheet), std::string(name)};
}

std::string style_entry(std::string_view id) { return "styles/" + std::string(id) + ".uss.json"; }
std::string graph_entry(std::string_view id) { return "graphs/" + std::string(id) + ".graph.json"; }
std::string animation_entry(std::string_view id) { return "animations/" + std::string(id) + ".anim.json"; }
std::string state_machine_entry(std::string_view id) { return "animations/" + std::string(id) + ".states.json"; }
std::string script_entry(std::string_view id) { return "scripts/" + std::string(id) + ".lua"; }

std::optional<std::string> part_in(std::string_view name, std::string_view folder, std::string_view suffix) {
    if (!name.starts_with(folder) || !name.ends_with(suffix) || name.size() <= folder.size() + suffix.size()) return std::nullopt;
    return std::string(name.substr(folder.size(), name.size() - folder.size() - suffix.size()));
}

// --- Widgets ----------------------------------------------------------------------------------------------

namespace {

std::shared_mutex g_alias_lock;
std::map<std::string, std::string, std::less<>> g_aliases;

}  // namespace

std::span<const std::string_view> built_in_widgets() {
    static constexpr std::string_view kAll[] = {"Box", "Label", "Button", "Image", "DrawProvider", "ScrollView", "TextField", "ListView", "Canvas", "Instance"};
    return kAll;
}

int supported_widget_version(std::string_view type) {
    const auto all = built_in_widgets();
    return std::ranges::find(all, type) != all.end() ? 1 : 0;
}

void set_widget_aliases(std::map<std::string, std::string, std::less<>> aliases) {
    const std::unique_lock lock(g_alias_lock);
    g_aliases = std::move(aliases);
}

bool is_widget_alias(std::string_view type) {
    const std::shared_lock lock(g_alias_lock);
    return g_aliases.contains(type);
}

// --- Features ---------------------------------------------------------------------------------------------

using namespace feature;

bool is_supported_feature(std::string_view name) {
    static constexpr std::string_view kAll[] = {kScroll, kInput, kL10n, kData, kCanvas, kSprites, kStates, kText, kCursor, kMotion, kLayers, kMasonry};
    return std::ranges::find(kAll, name) != std::end(kAll);
}

std::string_view widget_feature(std::string_view type) {
    return type == "ScrollView" ? kScroll : type == "TextField" ? kInput : type == "ListView" ? kData : type == "Canvas" ? kCanvas : std::string_view();
}

const std::map<std::string_view, std::string_view>& prop_features() {
    static const auto table = [] {
        std::map<std::string_view, std::string_view> t{{"rich", kText}};
        for (const auto p : {"focusable", "tabIndex", "autofocus", "navUp", "navDown", "navLeft", "navRight", "focusScope", "draggable", "tooltip", "role",
                             "accessibleName", "accessibleDescription", "accessibleValue", "status", "actionHints"}) t.emplace(p, kInput);
        for (const auto p : {"textKey", "textArgs", "placeholderKey", "tooltipKey"}) t.emplace(p, kL10n);
        return t;
    }();
    return table;
}

std::string_view prop_feature(std::string_view prop) {
    const auto it = prop_features().find(prop);
    return it == prop_features().end() ? std::string_view() : it->second;
}

namespace {

std::string_view property_feature(std::string_view property) {
    static const std::map<std::string_view, std::string_view> table{
        {"transform-origin-x", kMotion}, {"transform-origin-y", kMotion}, {"-sb-layer", kLayers}, {"white-space", kText}, {"text-overflow", kText},
        {"-sb-max-lines", kText}, {"line-height", kText}, {"-sb-anchor", kCursor}, {"pointer-events", kCursor}, {"-sb-surface", kMasonry},
        {"-sb-text-effect", kMasonry}, {"-sb-pixel-grid", kMasonry}, {"-sb-font-grid", kMasonry}, {"-sb-baseline", kMasonry}, {"-sb-symbol", kMasonry},
        {"-sb-shadow-color", kMasonry}, {"-sb-caret", kMasonry}, {"-sb-border-align", kMasonry}, {"-sb-clip", kMasonry}, {"-sb-shadow-offset-x", kMasonry},
        {"-sb-shadow-offset-y", kMasonry}, {"-sb-shadow-blur", kMasonry}, {"-sb-text-shadow-color", kMasonry}, {"-sb-tooltip-offset", kMasonry}};
    const auto it = table.find(property);
    return it == table.end() ? std::string_view() : it->second;
}

}  // namespace

std::string_view style_feature(std::string_view property, const Value& value) {
    if (const std::string* s = value.string()) {
        if (property == "overflow" && *s == "scroll") return kScroll;
        if (is_device_length(*s) || (property == "-sb-sampling" && *s == "nearest-raw")) return kMasonry;
    }
    return property_feature(property);
}

std::string_view track_feature(std::string_view property) {
    if (property.starts_with("style:")) return property_feature(property.substr(6));
    return property.starts_with("prop:") ? prop_feature(property.substr(5)) : std::string_view();
}

std::string_view selector_feature(std::string_view selector) {
    for (const std::string_view state : {":focus-visible", ":invalid"}) {
        for (std::size_t at = selector.find(state); at != std::string_view::npos; at = selector.find(state, at + state.size())) {
            const std::size_t end = at + state.size();
            if (end == selector.size() || !(word_char(selector[end]) || selector[end] == '-')) return kInput;
        }
    }
    return {};
}

namespace {

// Looks through values for a string that `test` accepts.
class Scan {
public:
    explicit Scan(const std::set<std::string, std::less<>>& sheets) : sheets_(sheets) {}
    std::string hit;

    void value(const Value& v) {
        if (!hit.empty()) return;
        if (const std::string* s = v.string()) {
            const auto ref = parse_sprite_ref(*s);
            if (ref && sheets_.contains(ref->sheet)) hit = *s;
        } else if (const Array* a = v.array()) {
            for (const Value& i : *a) value(i);
        } else if (const Object* o = v.object()) {
            for (const Field& f : *o) value(f.second);
        }
    }
    void map(const ValueMap& m) { for (const auto& [k, v] : m) value(v); }
    void param(const Param& p) { if (p.default_value) value(*p.default_value); }
    void node(const Node& n) {  // slots before children: the order the reference is reported in
        map(n.props);
        map(n.style);
        if (n.instance) {
            map(n.instance->params);
            for (const Override& o : n.instance->overrides) map(o.props), map(o.style);
            for (const auto& [slot, nodes] : n.instance->slots) for (const auto& c : nodes) node(*c);
        }
        for (const auto& c : n.children) node(*c);
    }
    void graph(const std::vector<GraphNode>& nodes) { for (const GraphNode& n : nodes) map(n.inputs), map(n.props); }

private:
    const std::set<std::string, std::less<>>& sheets_;
};

void declare(Archive& a, const std::vector<std::string>& features) {
    a.manifest.features.insert(a.manifest.features.end(), features.begin(), features.end());
    a.manifest.features = sorted_unique(std::move(a.manifest.features));
}

}  // namespace

std::string first_sprite_ref(const Archive& a) {
    std::set<std::string, std::less<>> sheets;
    for (const Dependency& d : a.dependencies.rows) if (d.kind == DependencyKind::kSprites) sheets.insert(d.id);
    if (sheets.empty()) return {};
    Scan scan(sheets);
    scan.node(*a.document.root);
    if (a.document.component) {
        for (const Param& p : a.document.component->params) scan.param(p);
        for (const SignalDef& e : a.document.component->signals) for (const Param& p : e.args) scan.param(p);
    }
    for (const auto& [id, sheet] : a.styles) {
        scan.map(sheet.variables);
        for (const Rule& r : sheet.rules) scan.map(r.style);
    }
    for (const auto& [id, g] : a.graphs) {
        for (const Param& v : g.variables) scan.param(v);
        scan.graph(g.nodes);
        for (const GraphFunction& f : g.functions) scan.graph(f.nodes);
    }
    for (const auto& [id, c] : a.animations) for (const AnimTrack& t : c.tracks) for (const AnimKey& k : t.keys) scan.value(k.value);
    return scan.hit;
}

std::vector<std::string> used_features(const Archive& a) {
    std::set<std::string_view> out;
    const auto style = [&](const ValueMap& m) { for (const auto& [k, v] : m) out.insert(style_feature(k, v)); };
    const auto props = [&](const ValueMap& m) { for (const auto& [k, v] : m) out.insert(prop_feature(k)); };
    each_node(*a.document.root, [&](const Node& n) {
        out.insert(widget_feature(n.type));
        props(n.props);
        style(n.style);
        if (n.instance) for (const Override& o : n.instance->overrides) props(o.props), style(o.style);
    });
    if (!first_sprite_ref(a).empty()) out.insert(kSprites);
    if (!a.state_machines.empty()) out.insert(kStates);
    for (const auto& [id, sheet] : a.styles) {
        for (const Rule& r : sheet.rules) {
            out.insert(selector_feature(r.selector));
            style(r.style);
            if (std::ranges::any_of(r.transitions, [](const Transition& t) { return t.easing.bezier.has_value(); })) out.insert(kMotion);
        }
    }
    for (const auto& [id, clip] : a.animations) {
        for (const AnimTrack& t : clip.tracks) {
            out.insert(track_feature(t.property));
            if (std::ranges::any_of(t.keys, [](const AnimKey& k) { return k.easing.bezier.has_value(); })) out.insert(kMotion);
        }
    }
    out.erase(std::string_view());
    return {out.begin(), out.end()};
}

void infer_features(Archive& a) { declare(a, used_features(a)); }

void imply_retro_gated(Archive& a, Findings& d) {
    std::vector<std::string> implied;
    for (const std::string& f : used_features(a)) {
        if ((f != kMotion && f != kLayers) || std::ranges::binary_search(a.manifest.features, f)) continue;
        d.info("UNDECLARED_FEATURE", kManifest, "/requires", "Implied \"" + f + "\" (the document predates it); saving declares it");
        implied.push_back(f);
    }
    declare(a, implied);
}

}  // namespace mason::ui::author
