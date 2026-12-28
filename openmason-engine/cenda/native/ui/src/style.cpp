#include "style.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <tuple>

namespace mason::ui {

// --- Properties -----------------------------------------------------------------------------------------

namespace {

using Kind = PropertyKind;

struct Property {
    Kind kind;
    uint32_t effects = 0;
    bool device = false;               // "Ndpx" allowed
    std::vector<std::string_view> words = {};  // sorted
};

using Table = std::map<std::string_view, Property>;

const Table& properties() {
    static const Table table = [] {
        const std::vector<std::string_view> align{"auto", "baseline", "center", "flex-end", "flex-start", "space-around",
                                                  "space-between", "space-evenly", "stretch"};
        const auto words = [](uint32_t effects, std::vector<std::string_view> w) { return Property{Kind::kKeyword, effects, false, std::move(w)}; };
        const Property box{Kind::kLength, kLayout, true}, inset{Kind::kLengthNoAuto, kLayout, true};
        const Property move{Kind::kLengthNoAuto, kVisual, true}, origin{Kind::kLengthNoAuto, kVisual, false};
        const Property offset{Kind::kLengthNoAuto, 0, true}, color{Kind::kColor};
        return Table{
            {"display", words(kLayout | kPaintOrder, {"flex", "none"})},
            {"position", words(kLayout, {"absolute", "relative"})},
            {"flex-direction", words(kLayout, {"column", "column-reverse", "row", "row-reverse"})},
            {"flex-wrap", words(kLayout, {"nowrap", "wrap", "wrap-reverse"})},
            {"justify-content", words(kLayout, {"center", "flex-end", "flex-start", "space-around", "space-between", "space-evenly"})},
            {"align-items", words(kLayout, align)}, {"align-self", words(kLayout, align)}, {"align-content", words(kLayout, align)},
            {"flex-grow", {Kind::kNumber, kLayout}}, {"flex-shrink", {Kind::kNumber, kLayout}}, {"aspect-ratio", {Kind::kNumber, kLayout}},
            {"scale", {Kind::kNumber, kVisual}}, {"rotate", {Kind::kNumber, kVisual}},
            {"flex-basis", box}, {"width", box}, {"height", box}, {"min-width", box}, {"min-height", box}, {"max-width", box}, {"max-height", box},
            {"margin-left", box}, {"margin-top", box}, {"margin-right", box}, {"margin-bottom", box},
            {"left", box}, {"top", box}, {"right", box}, {"bottom", box},
            {"padding-left", inset}, {"padding-top", inset}, {"padding-right", inset}, {"padding-bottom", inset},
            {"border-left-width", inset}, {"border-top-width", inset}, {"border-right-width", inset}, {"border-bottom-width", inset},
            {"row-gap", inset}, {"column-gap", inset},
            {"translate-x", move}, {"translate-y", move}, {"transform-origin-x", origin}, {"transform-origin-y", origin},
            {"font-size", {Kind::kLengthNoAuto, kMeasure | kInherited, true}}, {"line-height", {Kind::kLengthNoAuto, kMeasure | kInherited, true}},
            {"border-radius", offset}, {"opacity", {Kind::kUnit, kSubtreePaint}},
            {"color", {Kind::kColor, kInherited}}, {"background-color", color}, {"border-color", color}, {"-sb-tint", color},
            {"background-image", {Kind::kString}}, {"font", {Kind::kString, kMeasure | kInherited}},
            {"visibility", words(kSubtreePaint | kInherited, {"hidden", "visible"})},
            {"overflow", words(kLayout | kVisual, {"hidden", "scroll", "visible"})},
            {"picking-mode", words(0, {"ignore", "position"})}, {"pointer-events", words(kInherited, {"auto", "none"})},
            {"text-align", words(kInherited, {"center", "left", "right"})},
            {"white-space", words(kMeasure | kInherited, {"normal", "nowrap", "pre-wrap"})},
            {"text-overflow", words(kMeasure, {"clip", "ellipsis"})}, {"-sb-max-lines", {Kind::kNumber, kMeasure}},
            {"-sb-layer", {Kind::kNumber, kVisual | kPaintOrder}}, {"-sb-anchor", words(kVisual | kPaintOrder, {"none", "pointer"})},
            {"-sb-image-scale", words(0, {"integer", "nine-slice", "stretch", "tile"})},
            {"-sb-sampling", words(0, {"linear", "nearest", "nearest-raw"})},
            {"-sb-surface", {Kind::kName}}, {"-sb-symbol", {Kind::kName}},
            {"-sb-text-effect", words(0, {"none", "shadow", "title"})}, {"-sb-pixel-grid", words(0, {"device", "none"})},
            {"-sb-font-grid", words(0, {"half", "none"})}, {"-sb-caret", words(0, {"bar", "underscore"})},
            {"-sb-border-align", words(0, {"center", "inside"})}, {"-sb-clip", words(0, {"antialias", "hard"})},
            {"-sb-baseline", offset}, {"-sb-tooltip-offset", offset},
            {"-sb-shadow-color", color}, {"-sb-shadow-offset-x", offset}, {"-sb-shadow-offset-y", offset}, {"-sb-shadow-blur", offset},
            {"-sb-text-shadow-color", {Kind::kColor, kInherited}},
        };
    }();
    return table;
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool is_ident_start(char c) { return is_letter(c) || c == '_' || c == '-'; }
bool is_ident_char(char c) { return is_ident_start(c) || is_digit(c); }

// -?(0|[1-9][0-9]*)(\.[0-9]+)? followed by `suffix`
bool is_measure(std::string_view s, std::string_view suffix) {
    if (!s.ends_with(suffix)) return false;
    s.remove_suffix(suffix.size());
    if (s.starts_with('-')) s.remove_prefix(1);
    std::size_t i = 0;
    while (i < s.size() && is_digit(s[i])) i++;
    if (i == 0 || (i > 1 && s[0] == '0')) return false;
    if (i == s.size()) return true;
    return s[i] == '.' && i + 1 < s.size() && std::ranges::all_of(s.substr(i + 1), is_digit);
}

}  // namespace

// ([a-z0-9_.-]{1,64}:)?[a-z][a-z0-9-]{0,63}
bool is_theme_name(std::string_view s) {
    const auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
    if (const std::size_t colon = s.find(':'); colon != std::string_view::npos) {
        if (colon == 0 || colon > 64 || !std::ranges::all_of(s.substr(0, colon), [&](char c) {
                return lower(c) || is_digit(c) || c == '_' || c == '.' || c == '-'; })) return false;
        s.remove_prefix(colon + 1);
    }
    return !s.empty() && s.size() <= 64 && lower(s[0])
        && std::ranges::all_of(s, [&](char c) { return lower(c) || is_digit(c) || c == '-'; });
}

namespace {

float parse_float(std::string_view s, float fallback) {
    float value = fallback;
    const auto end = s.data() + s.size();
    const auto r = std::from_chars(s.data(), end, value);
    return r.ec == std::errc() && r.ptr == end ? value : fallback;
}

}  // namespace

uint32_t property_effects(std::string_view property) {
    const auto it = properties().find(property);
    return it == properties().end() ? 0 : it->second.effects;
}

std::optional<PropertyKind> property_kind(std::string_view property) {
    const auto it = properties().find(property);
    return it == properties().end() ? std::nullopt : std::optional(it->second.kind);
}

std::vector<std::string_view> property_names() {
    std::vector<std::string_view> out;
    for (const auto& [name, p] : properties()) out.push_back(name);
    return out;
}

std::vector<std::string_view> property_words(std::string_view property) {
    const auto it = properties().find(property);
    return it == properties().end() ? std::vector<std::string_view>() : it->second.words;
}

bool is_identifier(std::string_view s) { return !s.empty() && is_ident_start(s[0]) && std::ranges::all_of(s, is_ident_char); }

bool is_device_length(std::string_view s) { return is_measure(s, "dpx"); }

bool is_custom_property(std::string_view name) {
    return name.size() > 2 && name.starts_with("--") && std::ranges::all_of(name, is_ident_char);
}

std::string_view variable_reference(const Value& v) {
    const std::string* s = v.string();
    if (s == nullptr || !s->starts_with("var(--") || !s->ends_with(")")) return {};
    return std::string_view(*s).substr(4, s->size() - 5);
}

std::string style_problem(const std::string& name, const Value& value) {
    const auto it = properties().find(name);
    if (it == properties().end()) return {};
    const Property& p = it->second;
    const std::string* s = value.string();
    if (s != nullptr) {
        const std::string_view ref = variable_reference(value);
        if (ref.size() > 2 && std::ranges::all_of(ref, is_ident_char)) return {};
        if (is_measure(*s, "dpx")) return p.device ? "" : "device pixels (\"Ndpx\") are not allowed here";
    }
    const double* n = value.number();
    switch (p.kind) {
        case Kind::kLength:
            return n != nullptr || (s != nullptr && (*s == "auto" || is_measure(*s, "%"))) ? "" : "expected a number (px), \"N%\" or \"auto\"";
        case Kind::kLengthNoAuto:
            return n != nullptr || (s != nullptr && is_measure(*s, "%")) ? "" : "expected a number (px) or \"N%\"";
        case Kind::kNumber: return n != nullptr ? "" : "expected a number";
        case Kind::kUnit: return n != nullptr && *n >= 0 && *n <= 1 ? "" : "expected a number in [0, 1]";
        case Kind::kColor: return s != nullptr && is_hex_color(*s) ? "" : "expected \"#RRGGBB\" or \"#RRGGBBAA\"";
        case Kind::kString: return s != nullptr ? "" : "expected a asset";
        case Kind::kKeyword: return s != nullptr && std::ranges::binary_search(p.words, *s) ? "" : "expected one of " + bracketed(p.words);
        case Kind::kName: return s != nullptr && is_theme_name(*s) ? "" : "expected a theme name (\"name\" or \"namespace:name\")";
    }
    return {};
}

Length parse_length(const Value* v) {
    if (v == nullptr) return {};
    if (const double* n = v->number()) return {Length::Kind::kPoints, static_cast<float>(*n)};
    const std::string* s = v->string();
    if (s == nullptr) return {};
    if (*s == "auto") return {Length::Kind::kAuto};
    constexpr float kBad = std::numeric_limits<float>::quiet_NaN();
    for (const auto& [suffix, kind] : {std::pair{std::string_view("dpx"), Length::Kind::kDevice}, std::pair{std::string_view("%"), Length::Kind::kPercent}}) {
        if (!s->ends_with(suffix)) continue;
        const float value = parse_float(std::string_view(*s).substr(0, s->size() - suffix.size()), kBad);
        return value == value ? Length{kind, value} : Length{};
    }
    return {};
}

uint32_t parse_color(const Value* v, uint32_t fallback) {
    const std::string* s = v == nullptr ? nullptr : v->string();
    if (s == nullptr || !is_hex_color(*s)) return fallback;
    uint32_t bits = 0;
    std::from_chars(s->data() + 1, s->data() + s->size(), bits, 16);
    return s->size() == 7 ? 0xFF000000u | bits : bits >> 8 | bits << 24;
}

const Value* ComputedStyle::get(std::string_view property) const {
    const auto it = values.find(property);
    return it == values.end() ? nullptr : &it->second;
}

std::string_view ComputedStyle::keyword(std::string_view property, std::string_view fallback) const {
    const Value* v = get(property);
    const std::string* s = v == nullptr ? nullptr : v->string();
    return s == nullptr ? fallback : std::string_view(*s);
}

double ComputedStyle::number(std::string_view property, double fallback) const {
    const Value* v = get(property);
    const double* n = v == nullptr ? nullptr : v->number();
    return n == nullptr ? fallback : *n;
}

const Transition* ComputedStyle::transition(const std::string& property) const {
    auto it = transitions.find(property);
    if (it == transitions.end()) it = transitions.find("all");
    return it == transitions.end() ? nullptr : &it->second;
}

ComputedStyle ComputedStyle::inheriting(const ComputedStyle& parent) const {
    ComputedStyle out = *this;
    for (const auto& [property, value] : parent.values) {
        if ((property_effects(property) & kInherited) != 0) out.values.try_emplace(property, value);
    }
    return out;
}

ComputedStyle ComputedStyle::overlaid(const ValueMap& animated, const std::string& element, const Report& report) const {
    ComputedStyle out = *this;
    for (const auto& [property, raw] : animated) {
        const std::string_view ref = variable_reference(raw);
        const auto custom = customs.find(ref);
        const Value* v = ref.empty() ? &raw : custom == customs.end() ? nullptr : &custom->second;
        const std::string problem = v == nullptr ? "unresolved " + *raw.string() : style_problem(property, *v);
        if (problem.empty()) out.values[property] = *v;
        else report({Diagnostic::Severity::kWarning, "STYLE_VALUE", element, "animated " + property + ": " + problem});
    }
    return out;
}

uint32_t ComputedStyle::changes(const ComputedStyle& other) const {
    uint32_t effects = 0;
    // Two sorted maps, walked together.
    auto a = values.begin();
    auto b = other.values.begin();
    while (a != values.end() || b != other.values.end()) {
        if (b == other.values.end() || (a != values.end() && a->first < b->first)) effects |= property_effects((a++)->first);
        else if (a == values.end() || b->first < a->first) effects |= property_effects((b++)->first);
        else {
            if (!(a->second == b->second)) effects |= property_effects(a->first);
            ++a;
            ++b;
        }
    }
    return effects;
}

// --- Selectors ------------------------------------------------------------------------------------------

bool Styled::enabled_in_hierarchy() const {
    for (const Styled* e = this; e != nullptr; e = e->parent) if (!e->enabled) return false;
    return true;
}

bool Styled::has_class(std::string_view c) const { return std::ranges::find(classes, c) != classes.end(); }
bool Styled::has_state(std::string_view s) const { return s == "disabled" ? !enabled_in_hierarchy() : states.contains(s); }

namespace {

bool matches_compound(const Selector::Compound& c, const Styled& e) {
    return (c.type.empty() || c.type == e.type) && std::ranges::all_of(c.names, [&](const std::string& n) { return n == e.name; })
        && std::ranges::all_of(c.classes, [&](const std::string& n) { return e.has_class(n); })
        && std::ranges::all_of(c.states, [&](const std::string& s) { return e.has_state(s); });
}

// Compounds [0, count) against the ancestors of `e`, right to left with backtracking.
bool matches_ancestors(const std::vector<Selector::Compound>& compounds, std::size_t count, const Styled& e) {
    if (count == 0) return true;
    const Selector::Compound& c = compounds[count - 1];
    for (const Styled* a = e.parent; a != nullptr; a = a->parent) {
        if (matches_compound(c, *a) && matches_ancestors(compounds, count - 1, *a)) return true;
        if (c.child) return false;
    }
    return false;
}

std::string_view strip(std::string_view s) {
    const auto space = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}

constexpr std::size_t kMaxSelectorLength = 1024, kMaxCompounds = 32;

// The length of UTF-8 text in UTF-16 units, which is what the format counts.
std::size_t units(std::string_view s) {
    std::size_t n = 0;
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        n += (u & 0xC0U) == 0x80U ? 0 : u >= 0xF0U ? 2 : 1;
    }
    return n;
}

Selector parse_selector(std::string_view s, const States& custom) {
    const auto fail = [&](std::size_t at, std::size_t start) {
        if (at >= s.size()) throw std::invalid_argument("incomplete selector at " + std::to_string(units(s.substr(0, start))));
        std::size_t end = at + 1;
        while (end < s.size() && (static_cast<unsigned char>(s[end]) & 0xC0U) == 0x80U) end++;
        throw std::invalid_argument("unexpected '" + std::string(s.substr(at, end - at)) + "' at " + std::to_string(units(s.substr(0, at))));
    };
    if (s.empty()) throw std::invalid_argument("empty selector");
    Selector out;
    int ids = 0, classes = 0, types = 0;
    std::size_t i = 0;
    while (true) {
        const std::size_t start = i;
        Selector::Compound c;
        if (s[i] == '*') {
            i++;
        } else if (s[i] >= 'A' && s[i] <= 'Z') {
            while (i < s.size() && (is_letter(s[i]) || is_digit(s[i]))) i++;
            c.type = s.substr(start, i - start);
            types++;
        }
        while (i < s.size() && (s[i] == '.' || s[i] == '#' || s[i] == ':')) {
            const char kind = s[i++];
            const std::size_t from = i;
            if (i < s.size() && is_ident_start(s[i])) while (i < s.size() && is_ident_char(s[i])) i++;
            if (i == from) fail(from, start);
            const std::string ident(s.substr(from, i - from));
            if (kind == ':' && !is_built_in_state(ident) && !custom.contains(ident)) {
                throw std::invalid_argument("unknown pseudo-state ':" + ident + "' (declare it in customStates)");
            }
            (kind == '#' ? c.names : kind == '.' ? c.classes : c.states).push_back(ident);
            (kind == '#' ? ids : classes)++;
        }
        if (i == start) fail(start, start);
        out.compounds.push_back(std::move(c));
        if (out.compounds.size() > kMaxCompounds) throw std::invalid_argument("more than " + std::to_string(kMaxCompounds) + " compound selectors");
        if (i == s.size()) break;
        const std::size_t gap = i;
        while (i < s.size() && s[i] == ' ') i++;
        if (i < s.size() && s[i] == '>') {
            out.compounds.back().child = true;
            do { i++; } while (i < s.size() && s[i] == ' ');
        } else if (i == gap) {
            fail(i, i);
        }
        if (i == s.size()) throw std::invalid_argument("selector ends with a combinator");
    }
    out.specificity = std::min(ids, 1023) << 20 | std::min(classes, 1023) << 10 | std::min(types, 1023);
    return out;
}

}  // namespace

bool Selector::matches(const Styled& e) const {
    return matches_compound(compounds.back(), e) && matches_ancestors(compounds, compounds.size() - 1, e);
}

bool is_built_in_state(std::string_view s) {
    return s == "hover" || s == "active" || s == "focus" || s == "disabled" || s == "checked" || s == "focus-visible" || s == "invalid";
}

namespace {

std::vector<Selector> selectors_of(std::string_view list, const States& custom) {
    if (units(list) > kMaxSelectorLength) throw std::invalid_argument("selector longer than " + std::to_string(kMaxSelectorLength) + " characters");
    std::vector<Selector> out;
    for (std::size_t from = 0;;) {
        const std::size_t comma = list.find(',', from);
        out.push_back(parse_selector(strip(list.substr(from, comma - from)), custom));
        if (comma == std::string_view::npos) return out;
        from = comma + 1;
    }
}

}  // namespace

std::vector<Selector> parse_selectors(std::string_view list, const States& custom) {
    try {
        return selectors_of(list, custom);
    } catch (const std::invalid_argument& e) {
        throw std::invalid_argument("invalid selector '" + std::string(list) + "': " + e.what());
    }
}

std::string selector_problem(std::string_view list, const States& custom) {
    try {
        selectors_of(list, custom);
        return {};
    } catch (const std::invalid_argument& e) {
        return e.what();
    }
}

// --- Sheets and the cascade -------------------------------------------------------------------------------

CompiledSheet::CompiledSheet(std::string sheet_id, std::shared_ptr<const Sheet> sheet, const Report& report)
    : id(std::move(sheet_id)), source(std::move(sheet)) {
    const States states(source->custom_states.begin(), source->custom_states.end());
    for (std::size_t rule = 0; rule < source->rules.size(); rule++) {
        try {
            for (Selector& s : parse_selectors(source->rules[rule].selector, states)) {
                const Selector::Compound& subject = s.compounds.back();
                const std::size_t at = entries_.size();
                if (!subject.names.empty()) by_name_[subject.names[0]].push_back(at);
                else if (!subject.classes.empty()) by_class_[subject.classes[0]].push_back(at);
                else if (!subject.type.empty()) by_type_[subject.type].push_back(at);
                else universal_.push_back(at);
                entries_.push_back({rule, std::move(s)});
            }
        } catch (const std::invalid_argument& e) {
            report({Diagnostic::Severity::kError, "STYLE_VALUE", "", "sheet " + id + " rule " + std::to_string(rule) + ": " + e.what()});
        }
    }
}

bool SheetBinding::applies(const Styled& element) const {
    if (scope == nullptr) return true;
    for (const Styled* e = &element; e != nullptr; e = e->parent) if (e == scope) return true;
    return false;
}

std::vector<Match> match_rules(const Styled& element, const std::vector<SheetBinding>& sheets) {
    std::vector<Match> out;
    for (const SheetBinding& b : sheets) {
        if (!b.applies(element)) continue;
        const auto first = static_cast<std::ptrdiff_t>(out.size());
        b.sheet->candidates(element, [&](const CompiledSheet::Entry& e) {
            // A rule counts once, at its most specific matching selector.
            const auto known = std::find_if(out.begin() + first, out.end(), [&](const Match& m) { return m.rule == e.rule; });
            if (known != out.end() && e.selector.specificity <= known->specificity) return;
            if (!e.selector.matches(element)) return;
            if (known != out.end()) known->specificity = e.selector.specificity;
            else out.push_back({&b, e.rule, e.selector.specificity});
        });
    }
    std::ranges::stable_sort(out, {}, [](const Match& m) { return std::tuple(m.binding->rank, m.specificity, m.binding->order, m.rule); });
    return out;
}

namespace {

void overlay(ValueMap& onto, const ValueMap& layer) {
    for (const auto& [k, v] : layer) onto.insert_or_assign(k, v);
}

// Follows var() references from `name`; null when the chain is broken or a cycle (reported).
const Value* resolve_custom(const std::string& name, const ValueMap& raw, const std::string& element, const Report& report) {
    std::vector<std::string> seen;
    std::string at = name;
    while (true) {
        const Value& v = raw.find(at)->second;
        const std::string target(variable_reference(v));
        if (target.empty()) return &v;
        if (std::ranges::find(seen, at) != seen.end()) {
            std::string chain;
            for (const std::string& s : seen) chain += (chain.empty() ? "" : ", ") + s;
            report({Diagnostic::Severity::kWarning, "VARIABLE_CYCLE", element, "custom property " + at + " refers to itself through [" + chain + "]"});
            return nullptr;
        }
        seen.push_back(at);
        if (!raw.contains(target)) {
            report({Diagnostic::Severity::kWarning, "UNRESOLVED_VARIABLE", element, at + ": var(" + target + ") is not defined"});
            return nullptr;
        }
        at = target;
    }
}

}  // namespace

ComputedStyle cascade(const Styled& element, const std::vector<SheetBinding>& sheets, const std::vector<const ValueMap*>& layers,
                      const ComputedStyle& parent, const std::string& key, const Report& report) {
    ComputedStyle out;
    ValueMap declared;
    for (const Match& m : match_rules(element, sheets)) {
        const Rule& rule = m.binding->sheet->source->rules[m.rule];
        overlay(declared, rule.style);
        for (const Transition& t : rule.transitions) out.transitions.insert_or_assign(t.property, t);
    }
    for (const ValueMap* layer : layers) overlay(declared, *layer);

    // Custom properties: the parent's, then the variables of sheets attached at this element, then its own.
    ValueMap customs = parent.customs;
    std::vector<const SheetBinding*> attached;
    for (const SheetBinding& b : sheets) {
        if (b.scope == &element || (b.scope == nullptr && element.parent == nullptr)) attached.push_back(&b);
    }
    std::ranges::stable_sort(attached, {}, [](const SheetBinding* b) { return std::pair(b->rank, b->order); });
    for (const SheetBinding* b : attached) overlay(customs, b->sheet->source->variables);
    for (const auto& [k, v] : declared) if (is_custom_property(k)) customs.insert_or_assign(k, v);
    for (const auto& [name, unused] : customs) {
        if (const Value* v = resolve_custom(name, customs, key, report)) out.customs.emplace(name, *v);
    }

    for (const auto& [property, raw] : declared) {
        if (is_custom_property(property)) continue;
        const Value* v = &raw;
        if (const std::string_view ref = variable_reference(raw); !ref.empty()) {
            const auto custom = out.customs.find(ref);
            if (custom == out.customs.end()) {
                report({Diagnostic::Severity::kWarning, "UNRESOLVED_VARIABLE", key, property + ": " + *raw.string() + " is not defined"});
                continue;
            }
            v = &custom->second;
        }
        if (const std::string problem = style_problem(property, *v); !problem.empty()) {
            report({Diagnostic::Severity::kWarning, "STYLE_VALUE", key, property + ": " + problem});
            continue;
        }
        out.values.emplace(property, *v);
    }
    return out;
}

SelectorUse::SelectorUse(const std::vector<SheetBinding>& sheets) {
    const auto note = [](Table& t, const std::vector<std::string>& names, Reach r) {
        for (const std::string& n : names) {
            Reach& known = t.try_emplace(n, Reach::kNone).first->second;
            known = std::max(known, r);
        }
    };
    for (const SheetBinding& b : sheets) {
        for (const CompiledSheet::Entry& e : b.sheet->entries()) {
            for (const Selector::Compound& c : e.selector.compounds) {
                const Reach r = &c == &e.selector.compounds.back() ? Reach::kSelf : Reach::kSubtree;
                note(classes_, c.classes, r);
                note(states_, c.states, r);
            }
        }
    }
}

SelectorUse::Reach SelectorUse::reach(const Table& t, std::string_view key) {
    const auto it = t.find(key);
    return it == t.end() ? Reach::kNone : it->second;
}

SelectorUse::Reach SelectorUse::of_state(std::string_view s) const {
    const Reach r = reach(states_, s);
    return s == "disabled" && r != Reach::kNone ? Reach::kSubtree : r;  // descendants match :disabled too
}

}  // namespace mason::ui
