#include "animated_property.hpp"

#include <algorithm>
#include <cmath>

namespace mason::ui {

namespace {

const Value* pointer(const std::optional<Value>& v) { return v ? &*v : nullptr; }

constexpr std::string_view kInterpNames[] = {"number", "integer", "length", "opacity", "color", "visibility", "discrete"};

// To the nearest integer, halves up; within what a long holds.
double round_half_up(double v) {
    const double down = std::floor(v);
    return std::clamp(v - down >= 0.5 ? down + 1 : down, -9.2e18, 9.2e18);
}

// A length in `unit`, to four decimals.
Value in_unit(double v, std::string_view unit) {
    const double r = round_half_up(v * 1e4) / 1e4;
    return (r == std::rint(r) ? std::to_string(static_cast<long long>(r)) : java_text(r)).append(unit);
}

std::string_view unit_of(Length::Kind kind) { return kind == Length::Kind::kPercent ? "%" : "dpx"; }
bool has_unit(Length::Kind kind) { return kind == Length::Kind::kPercent || kind == Length::Kind::kDevice; }

bool is_color(const Value* v) { return v != nullptr && v->string() != nullptr && v->string()->starts_with('#'); }

Value color_text(uint32_t argb) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out = "#";
    for (const int shift : {16, 8, 0, 24}) {
        out += kHex[argb >> (shift + 4) & 15];
        out += kHex[argb >> shift & 15];
    }
    return out;
}

// fn(a, b) of every ARGB byte.
template <typename Fn>
Value mix_colors(const Value& a, const Value& b, Fn&& fn) {
    const uint32_t x = parse_color(&a, 0), y = parse_color(&b, 0);
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        out |= static_cast<uint32_t>(fn(static_cast<int>(x >> shift & 255), static_cast<int>(y >> shift & 255))) << shift;
    }
    return color_text(out);
}

Interp style_interp(std::string_view name, PropertyKind kind) {
    if (name == "visibility") return Interp::kVisibility;
    if (name == "-sb-layer") return Interp::kDiscrete;
    switch (kind) {
        case PropertyKind::kLength:
        case PropertyKind::kLengthNoAuto: return Interp::kLength;
        case PropertyKind::kNumber: return Interp::kNumber;
        case PropertyKind::kUnit: return Interp::kOpacity;
        case PropertyKind::kColor: return Interp::kColor;
        default: return Interp::kDiscrete;
    }
}

// What reduced motion takes away.
constexpr std::string_view kMotion[] = {"translate-x", "translate-y", "scale", "rotate", "left", "top", "right", "bottom", "width", "height",
    "margin-left", "margin-top", "margin-right", "margin-bottom", "flex-basis", "flex-grow"};

// Sizes: a curve that goes past its end does not make one negative.
constexpr std::string_view kSizes[] = {"width", "height", "min-width", "min-height", "max-width", "max-height", "font-size", "line-height", "row-gap", "column-gap"};
bool is_size(std::string_view name) {
    return std::ranges::find(kSizes, name) != std::end(kSizes) || name.starts_with("padding") || name.starts_with("border-") || name.starts_with("flex-");
}

// fn of two numbers or lengths of one unit, byte_fn of every byte of two colours; else `a`: auto and mixed units
// would need the layout.
template <typename Fn, typename ByteFn>
Value combined(Interp interp, const Value& a, const Value& b, Fn&& fn, ByteFn&& byte_fn) {
    if (interp == Interp::kColor) return is_color(&a) && is_color(&b) ? mix_colors(a, b, byte_fn) : a;
    if (a.number() != nullptr && b.number() != nullptr) {
        const double v = fn(*a.number(), *b.number());
        return interp == Interp::kInteger ? std::floor(v) : v;
    }
    if (interp != Interp::kLength) return a;
    const Length x = parse_length(&a), y = parse_length(&b);
    if (x.kind != y.kind || !has_unit(x.kind)) return a;
    return in_unit(fn(static_cast<double>(x.value), static_cast<double>(y.value)), unit_of(x.kind));
}

}  // namespace

std::optional<AnimatedProperty> AnimatedProperty::of_style(std::string_view name) {
    const auto kind = property_kind(name);
    return kind ? std::optional(AnimatedProperty{std::string(name), true, style_interp(name, *kind)}) : std::nullopt;
}

AnimatedProperty AnimatedProperty::of_prop(std::string name, ValueType type) {
    const Interp interp = type == ValueType::kNumber ? Interp::kNumber : type == ValueType::kInt ? Interp::kInteger : type == ValueType::kColor ? Interp::kColor : Interp::kDiscrete;
    return {std::move(name), false, interp};
}

bool AnimatedProperty::motion() const { return style && std::ranges::find(kMotion, name) != std::end(kMotion); }

bool AnimatedProperty::eased_by(const Transition* t) const {
    return t != nullptr && interp != Interp::kDiscrete && !(t->property == "all" && (property_effects(name) & kLayout) != 0);
}

Value AnimatedProperty::neutral(const Value* other) const {
    switch (interp) {
        case Interp::kOpacity: return 1;
        case Interp::kNumber:
        case Interp::kInteger: return name == "scale" ? 1 : 0;
        case Interp::kLength: return other != nullptr && other->string() != nullptr && other->string()->ends_with('%') ? Value("0%") : Value(0);
        case Interp::kColor: return color_text(is_color(other) ? parse_color(other, 0) & 0x00FFFFFFu : 0);
        case Interp::kVisibility: return "visible";
        case Interp::kDiscrete: break;
    }
    return other == nullptr ? Value() : *other;
}

Value AnimatedProperty::mix(const std::optional<Value>& start, const std::optional<Value>& end, float f) const {
    const Value from = start ? *start : neutral(pointer(end));
    const Value to = end ? *end : neutral(&from);
    constexpr float kRounding = 1e-6f;  // of a curve that only just reaches its ends
    if (f >= 1.0f && f <= 1.0f + kRounding) return to;
    if (f <= 0.0f && f >= -kRounding) return from;
    if (interp == Interp::kDiscrete) return f > 1.0f ? to : from;
    if (interp == Interp::kVisibility) {  // visible all the way when either end is
        if (f > 1.0f) return to;
        const std::string *x = from.string(), *y = to.string();
        return f < 0.0f || !(x == nullptr || y == nullptr || *x == "visible" || *y == "visible") ? from : Value("visible");
    }
    // A curve may go past its ends (f below 0, above 1); what has limits stays inside them, or as far outside as its ends are.
    const bool unit = interp == Interp::kOpacity, size = style && is_size(name);
    return combined(interp, from, to, [f, unit, size](double x, double y) {
        double v = x + (y - x) * static_cast<double>(f);
        if (unit || size) v = std::max(v, std::min({0.0, x, y}));
        return unit ? std::min(v, std::max({1.0, x, y})) : v;
    }, [f](int x, int y) {
        return std::clamp(static_cast<int>(round_half_up(static_cast<double>(static_cast<float>(x) + static_cast<float>(y - x) * f))), 0, 255);
    });
}

Value AnimatedProperty::sample(const std::vector<AnimKey>& keys, double t) const {
    if (t <= keys.front().time) return keys.front().value;
    const auto next = std::ranges::upper_bound(keys, t, {}, &AnimKey::time);
    if (next == keys.end()) return keys.back().value;
    const AnimKey& a = *(next - 1);
    return mix(a.value, next->value, a.easing.apply(static_cast<float>((t - a.time) / (next->time - a.time))));
}

Value AnimatedProperty::zero(const Value& other) const {
    if (interp == Interp::kColor) return "#00000000";
    const Length::Kind unit = interp == Interp::kLength ? parse_length(&other).kind : Length::Kind::kUnset;
    return has_unit(unit) ? Value("0" + std::string(unit_of(unit))) : Value(0);
}

bool AnimatedProperty::is_zero(const Value& delta) const {
    if (interp == Interp::kColor) return is_color(&delta) && parse_color(&delta, 1) == 0;
    if (interp != Interp::kLength) return delta.number() != nullptr && *delta.number() == 0;
    const Length l = parse_length(&delta);
    return l.is_length() && l.value == 0.0f;
}

Value AnimatedProperty::add(const std::optional<Value>& under, const Value& delta) const {
    const Value base = under ? *under : interp == Interp::kColor ? Value("#00000000") : neutral(&delta);
    return combined(interp, base, delta, [this](double x, double y) { return interp == Interp::kOpacity ? std::clamp(x + y, 0.0, 1.0) : x + y; },
                    [](int x, int y) { return std::min(255, x + y); });
}

std::string AnimatedProperty::delta_problem(const Value& v) const {
    if (!adds_up()) return "cannot add (composite add takes numbers, lengths, opacity and colours)";
    const bool fits = interp == Interp::kColor  ? is_color(&v) && style_problem("color", v).empty()
                    : v.number() != nullptr     ? true
                    : interp == Interp::kLength && has_unit(parse_length(&v).kind);
    return fits ? "" : "a " + std::string(kInterpNames[static_cast<std::size_t>(interp)]) + " delta cannot be " + java_text(v);
}

}  // namespace mason::ui
