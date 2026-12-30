#include "agent/args.hpp"

#include "core/files.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::editor::agent {

namespace {

bool blank(std::string_view s) {
    return s.find_first_not_of(" \t\r\n\f\v") == std::string_view::npos;
}

Refusal missing(std::string_view what, std::string_view key) {
    return Refusal("Missing required " + std::string(what) + ": " + std::string(key));
}

int to_int(const Value& v) {  // as Java narrows one
    if (v.is_integer()) return static_cast<int>(static_cast<std::uint32_t>(v.as_integer(0)));
    const double n = v.as_number(0);
    if (std::isnan(n)) return 0;
    return static_cast<int>(std::clamp(n, static_cast<double>(std::numeric_limits<int>::min()), static_cast<double>(std::numeric_limits<int>::max())));
}

template <typename T, typename F>
std::optional<std::vector<T>> numbers_of(const Value& args, std::string_view key, F convert) {
    const Array* const a = args[key].array();
    if (!a) return std::nullopt;
    std::vector<T> out;
    out.reserve(a->size());
    for (std::size_t i = 0; i < a->size(); ++i) {
        if (!(*a)[i].is_number()) throw Refusal(std::string(key) + "[" + std::to_string(i) + "] is not a number");
        out.push_back(convert((*a)[i]));
    }
    return out;
}

std::string listed(std::span<const std::string> names) {
    constexpr std::size_t kMost = 15;
    std::string out;
    for (std::size_t i = 0; i < std::min(names.size(), kMost); ++i) out += (i ? ", " : "") + names[i];
    if (names.size() > kMost) out += ", … (" + std::to_string(names.size()) + " total)";
    return out;
}

int edit_distance(std::string_view a, std::string_view b) {
    std::vector<int> before(b.size() + 1), now(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) before[j] = static_cast<int>(j);
    for (std::size_t i = 1; i <= a.size(); ++i) {
        now[0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= b.size(); ++j) now[j] = std::min({now[j - 1] + 1, before[j] + 1, before[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        std::swap(before, now);
    }
    return before[b.size()];
}

}  // namespace

std::string need_text(const Value& args, std::string_view key) {
    auto out = text_of(args, key);
    if (!out) throw missing("string argument", key);
    return *out;
}

std::optional<std::string> text_of(const Value& args, std::string_view key) {
    const std::string* const s = args[key].string();
    return s && !blank(*s) ? std::optional(*s) : std::nullopt;
}

double need_number(const Value& args, std::string_view key) {
    if (!args[key].is_number()) throw missing("numeric argument", key);
    return args[key].as_number(0);
}

std::optional<double> number_of(const Value& args, std::string_view key) {
    return args[key].is_number() ? std::optional(args[key].as_number(0)) : std::nullopt;
}

int need_int(const Value& args, std::string_view key) {
    if (!args[key].is_number()) throw missing("integer argument", key);
    return to_int(args[key]);
}

std::optional<int> int_of(const Value& args, std::string_view key) {
    return args[key].is_number() ? std::optional(to_int(args[key])) : std::nullopt;
}

int int_or(const Value& args, std::string_view key, int fallback) { return int_of(args, key).value_or(fallback); }

bool need_flag(const Value& args, std::string_view key) {
    if (!args[key].boolean()) throw missing("boolean argument", key);
    return *args[key].boolean();
}

bool flag_or(const Value& args, std::string_view key, bool fallback) { return args[key].as_bool(fallback); }

std::vector<int> need_ints(const Value& args, std::string_view key) {
    auto out = ints_of(args, key);
    if (!out || out->empty()) throw Refusal("Missing required non-empty array argument: " + std::string(key));
    return *std::move(out);
}

std::optional<std::vector<int>> ints_of(const Value& args, std::string_view key) { return numbers_of<int>(args, key, to_int); }

std::optional<std::vector<float>> floats_of(const Value& args, std::string_view key) {
    return numbers_of<float>(args, key, [](const Value& v) { return static_cast<float>(v.as_number(0)); });
}

std::array<float, 3> need_vec3(const Value& args, std::string_view key) {
    const auto out = vec3_of(args, key);
    if (!out) throw missing("[x,y,z] argument", key);
    return *out;
}

std::optional<std::array<float, 3>> vec3_of(const Value& args, std::string_view key) {
    const Value& v = args[key];
    if (v.is_null()) return std::nullopt;
    const Array* const a = v.array();
    if (!a || a->size() != 3 || !std::ranges::all_of(*a, &Value::is_number)) throw Refusal(std::string(key) + " must be a [x,y,z] number array");
    return std::array{static_cast<float>((*a)[0].as_number(0)), static_cast<float>((*a)[1].as_number(0)), static_cast<float>((*a)[2].as_number(0))};
}

std::array<int, 4> need_rgba(const Value& args, std::string_view key) {
    const Array* const a = args[key].array();
    if (!a || a->size() != 4) throw missing("[r,g,b,a] argument", key);
    return {int_at(*a, 0, key), int_at(*a, 1, key), int_at(*a, 2, key), int_at(*a, 3, key)};
}

std::vector<std::string> texts_of(const Value& args, std::string_view key) {
    const Value& v = args[key];
    if (v.is_null()) return {};
    if (!v.array()) throw Refusal(std::string(key) + " must be a string array");
    std::vector<std::string> out;
    for (const Value& e : *v.array()) {
        if (e.string() && !blank(*e.string())) out.push_back(*e.string());
    }
    return out;
}

std::optional<std::vector<std::pair<std::string, std::string>>> text_map_of(const Value& args, std::string_view key) {
    const Value& v = args[key];
    if (v.is_null()) return std::nullopt;
    if (!v.object()) throw Refusal("'" + std::string(key) + "' must be an object");
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& [name, value] : *v.object()) out.emplace_back(name, value.as_string());
    return out;
}

int int_at(const Array& numbers, std::size_t index, std::string_view name) {
    if (index >= numbers.size() || !numbers[index].is_number()) throw Refusal(std::string(name) + "[" + std::to_string(index) + "] is not a number");
    return to_int(numbers[index]);
}

Refusal unknown_entity(std::string_view kind, std::string_view given, std::span<const std::string> known, std::string_view list_tool) {
    std::string out = "No " + std::string(kind) + " '" + std::string(given) + "'.";
    if (known.empty()) {
        out += " None exist yet.";
    } else {
        if (const std::string near = closest(given, known); !near.empty()) out += " Did you mean '" + near + "'?";
        out += " Known " + std::string(kind) + "s: " + listed(known) + ".";
    }
    return Refusal(out + " (call " + std::string(list_tool) + "; names are case-sensitive)");
}

Refusal out_of_range(std::string_view what, long long given, long long low, long long high, std::string_view context, std::string_view list_tool) {
    const std::string w(what);
    return Refusal(w + " " + std::to_string(given) + " out of range; " + std::string(context) + " has " + w + "s " + std::to_string(low) + ".." + std::to_string(high) +
                   " (call " + std::string(list_tool) + ")");
}

Refusal invalid_choice(std::string_view what, std::string_view given, std::span<const std::string> valid) {
    std::string out = "Unknown " + std::string(what) + " '" + std::string(given) + "'.";
    if (const std::string near = closest(given, valid); !near.empty()) out += " Did you mean '" + near + "'?";
    return Refusal(out + " Valid: " + listed(valid) + ".");
}

std::string closest(std::string_view given, std::span<const std::string> candidates) {
    const std::string* best = nullptr;
    int least = std::numeric_limits<int>::max();
    for (const std::string& c : candidates) {
        if (const int d = edit_distance(lower(given), lower(c)); d < least) least = d, best = &c;
    }
    const int most = std::max(1, static_cast<int>(given.size()) / 3);
    return best && least > 0 && least <= most ? *best : std::string();
}

}  // namespace mason::editor::agent
