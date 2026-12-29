// What the values of FX enumerations are called, in files ("soft_disc") and in the editor ("soft disc").
#pragma once

#include "omformat/omfx.hpp"

#include <span>
#include <string>

namespace mason::editor::fx {

namespace omfx = cenda::omformat::omfx;

// By their number. For every enumeration of omformat/omfx.hpp.
template <typename E>
std::span<const char* const> names_of();

template <typename E>
const char* name_of(E value) {
    return names_of<E>()[static_cast<std::size_t>(value)];
}

std::string pretty(std::string_view name);
template <typename E>
std::string pretty_name(E value) {
    return pretty(name_of(value));
}

// Only built-in modules may use these.
constexpr bool is_intrinsic(omfx::Op op) { return op == omfx::Op::collide || op == omfx::Op::trail; }

// `base`, or base-2, base-3 .. : the first that `taken` says no to.
template <typename Taken>
std::string unique_name(std::string_view base, const Taken& taken) {
    const std::size_t first = base.find_first_not_of(" \t\r\n"), last = base.find_last_not_of(" \t\r\n");
    const std::string stem(first == std::string_view::npos ? "item" : base.substr(first, last - first + 1));
    if (!taken(stem)) return stem;
    for (int i = 2;; ++i) {
        if (std::string name = stem + "-" + std::to_string(i); !taken(name)) return name;
    }
}

std::string trimmed(std::string_view text);

}  // namespace mason::editor::fx
