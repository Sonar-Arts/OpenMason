// The cascade: selectors, compiled sheets, computed styles (docs/ui-program/ui-runtime.md section 5).
#pragma once

#include "document.hpp"

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mason::ui {

// A finding for the author. `code` is a UiRuntimeDiagnostic.Code by name.
struct Diagnostic {
    enum class Severity { kError, kWarning, kInfo } severity = Severity::kWarning;
    std::string code, element, message;
    friend bool operator==(const Diagnostic&, const Diagnostic&) = default;
};
using Report = std::function<void(Diagnostic)>;

// --- Properties -----------------------------------------------------------------------------------------

// What a change of a property costs; one table for all of the runtime.
enum PropertyEffect : uint32_t {
    kLayout = 1,        // pushed to Yoga
    kMeasure = 2,       // text or image size
    kVisual = 4,        // placement without Yoga
    kSubtreePaint = 8,  // repaints descendants outside its box too
    kInherited = 16,
    kPaintOrder = 32,
};
uint32_t property_effects(std::string_view property);
// What values a property takes; none for unknown and custom ones.
enum class PropertyKind { kLength, kLengthNoAuto, kNumber, kUnit, kColor, kString, kKeyword, kName };
std::optional<PropertyKind> property_kind(std::string_view property);
std::vector<std::string_view> property_names();  // sorted
std::vector<std::string_view> property_words(std::string_view property);  // of a keyword property, sorted
bool is_custom_property(std::string_view name);  // "--accent"
bool is_identifier(std::string_view s);  // names, classes, states, parameters, ports
bool is_theme_name(std::string_view s);  // "name" or "namespace:name"
bool is_device_length(std::string_view s);  // "2.5dpx"
// Why `value` does not fit `property`; empty when it does or the property is unknown.
std::string style_problem(const std::string& property, const Value& value);

struct Length {
    enum class Kind { kUnset, kPoints, kPercent, kAuto, kDevice } kind = Kind::kUnset;
    float value = std::numeric_limits<float>::quiet_NaN();

    bool is_fixed() const { return kind == Kind::kPoints || kind == Kind::kDevice; }
    bool is_length() const { return is_fixed() || kind == Kind::kPercent; }
    float px(float scale, float fallback) const {
        return kind == Kind::kPoints ? value * scale : kind == Kind::kDevice ? value : fallback;
    }
};
Length parse_length(const Value* v);
uint32_t parse_color(const Value* v, uint32_t fallback);  // 0xAARRGGBB
// "var(--x)" -> "--x"; empty when `v` is no reference.
std::string_view variable_reference(const Value& v);

class ComputedStyle {
public:
    ValueMap values, customs;
    std::map<std::string, Transition, std::less<>> transitions;

    const Value* get(std::string_view property) const;
    std::string_view keyword(std::string_view property, std::string_view fallback) const;
    bool is(std::string_view property, std::string_view word) const { return keyword(property, {}) == word; }
    double number(std::string_view property, double fallback) const;
    Length length(std::string_view property) const { return parse_length(get(property)); }
    uint32_t color(std::string_view property, uint32_t fallback) const { return parse_color(get(property), fallback); }
    // The property's transition, else the "all" one, else null.
    const Transition* transition(const std::string& property) const;

    bool collapsed() const { return is("display", "none"); }
    bool hidden() const { return is("visibility", "hidden"); }

    // This style with inherited properties it does not declare taken from `parent`.
    ComputedStyle inheriting(const ComputedStyle& parent) const;
    // This style with animated values on top; one that does not fit is reported and skipped.
    ComputedStyle overlaid(const ValueMap& animated, const std::string& element, const Report& report) const;
    // Effects of every property whose value differs, OR-ed.
    uint32_t changes(const ComputedStyle& other) const;

    friend bool operator==(const ComputedStyle&, const ComputedStyle&) = default;
};

// --- Selectors ------------------------------------------------------------------------------------------

// What selectors see of an element.
struct Styled {
    const Styled* parent = nullptr;
    std::string_view type = {};  // empty for a game's namespaced widgets: no type selector matches them
    std::string_view name = {};
    std::vector<std::string> classes = {};
    std::set<std::string, std::less<>> states = {};
    bool enabled = true;

    bool enabled_in_hierarchy() const;
    bool has_class(std::string_view c) const;
    bool has_state(std::string_view s) const;  // "disabled" is inherited
};

struct Selector {
    struct Compound {
        std::string type;  // empty: any
        std::vector<std::string> names, classes, states;
        bool child = false;  // must be the parent of the next compound, not just an ancestor
    };
    std::vector<Compound> compounds;  // the subject is the last
    int specificity = 0;

    bool matches(const Styled& element) const;
};
using States = std::set<std::string, std::less<>>;
bool is_built_in_state(std::string_view state);
// Throws std::invalid_argument naming the problem.
std::vector<Selector> parse_selectors(std::string_view list, const States& custom_states);
std::string selector_problem(std::string_view list, const States& custom_states);  // empty: none

// --- Sheets and the cascade -------------------------------------------------------------------------------

inline constexpr int kThemeRank = 0;
inline constexpr int kDocumentRank = 1000;  // a component nested n deep has rank 1000 - n

class CompiledSheet {
public:
    CompiledSheet(std::string sheet_id, std::shared_ptr<const Sheet> sheet, const Report& report);
    CompiledSheet(const CompiledSheet&) = delete;
    CompiledSheet& operator=(const CompiledSheet&) = delete;

    struct Entry {
        std::size_t rule;
        Selector selector;
    };

    const std::string id;
    const std::shared_ptr<const Sheet> source;
    const std::vector<Entry>& entries() const { return entries_; }
    // Calls fn(entry) for every selector that could match: those filed under the element's name, classes, type.
    template <typename Fn>
    void candidates(const Styled& element, Fn&& fn) const;

private:
    using Index = std::unordered_map<std::string, std::vector<std::size_t>>;
    std::vector<Entry> entries_;
    Index by_name_, by_class_, by_type_;
    std::vector<std::size_t> universal_;
};

struct SheetBinding {
    std::shared_ptr<const CompiledSheet> sheet;
    int rank = 0, order = 0;
    const Styled* scope = nullptr;  // null: everywhere

    bool applies(const Styled& element) const;
};

struct Match {
    const SheetBinding* binding;
    std::size_t rule;
    int specificity;
};
// Matching rules, lowest precedence first.
std::vector<Match> match_rules(const Styled& element, const std::vector<SheetBinding>& sheets);

// What the element's own rules and layers declare; inherited fallbacks are ComputedStyle::inheriting's.
ComputedStyle cascade(const Styled& element, const std::vector<SheetBinding>& sheets,
                      const std::vector<const ValueMap*>& layers, const ComputedStyle& parent,
                      const std::string& element_key, const Report& report);

// Whom a change of a class or state can restyle, from the selectors that test it.
class SelectorUse {
public:
    enum class Reach { kNone, kSelf, kSubtree };
    explicit SelectorUse(const std::vector<SheetBinding>& sheets);
    Reach of_class(std::string_view c) const { return reach(classes_, c); }
    Reach of_state(std::string_view s) const;

private:
    using Table = std::map<std::string, Reach, std::less<>>;
    static Reach reach(const Table& t, std::string_view key);
    Table classes_, states_;
};

template <typename Fn>
void CompiledSheet::candidates(const Styled& element, Fn&& fn) const {
    const auto feed = [&](const Index& index, std::string_view key) {
        if (index.empty()) return;
        const auto it = index.find(std::string(key));
        if (it != index.end()) for (const std::size_t i : it->second) fn(entries_[i]);
    };
    if (!element.name.empty()) feed(by_name_, element.name);
    for (const std::string& c : element.classes) feed(by_class_, c);
    if (!element.type.empty()) feed(by_type_, element.type);
    for (const std::size_t i : universal_) fn(entries_[i]);
}

}  // namespace mason::ui
