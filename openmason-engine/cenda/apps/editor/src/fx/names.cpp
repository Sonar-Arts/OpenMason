#include "fx/names.hpp"

#include "omfx/omfx_internal.hpp"

#include <algorithm>

namespace mason::editor::fx {

template <typename E>
std::span<const char* const> names_of() {
    return omfx::detail::Names<E>::all;
}

template std::span<const char* const> names_of<omfx::ValueType>();
template std::span<const char* const> names_of<omfx::Stage>();
template std::span<const char* const> names_of<omfx::Op>();
template std::span<const char* const> names_of<omfx::Shape>();
template std::span<const char* const> names_of<omfx::Sprite>();
template std::span<const char* const> names_of<omfx::Orientation>();
template std::span<const char* const> names_of<omfx::Priority>();
template std::span<const char* const> names_of<omfx::Trigger>();
template std::span<const char* const> names_of<omfx::Simulation>();
template std::span<const char* const> names_of<omfx::ParameterType>();
template std::span<const char* const> names_of<omfx::Target>();
template std::span<const char* const> names_of<omfx::EventTrigger>();
template std::span<const char* const> names_of<omfx::CueTrigger>();

std::string pretty(std::string_view name) {
    std::string out(name);
    std::ranges::replace(out, '_', ' ');
    return out;
}

std::string trimmed(std::string_view text) {
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    return first == std::string_view::npos ? "" : std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

}  // namespace mason::editor::fx
