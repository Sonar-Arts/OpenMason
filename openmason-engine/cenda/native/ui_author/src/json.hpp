// Strict JSON for the entries of UI archives, and the one text a value is written as (wire contract section 3).
#pragma once

#include "record.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace mason::ui::author {

inline constexpr int kJsonDepth = 256;

// The value with its objects sorted, or none with the reason reported against `entry`.
std::optional<Value> parse_json(std::string_view text, std::string_view entry, Findings& findings);
std::string write_json(const Value& v);
bool is_utf8(std::string_view s);

}  // namespace mason::ui::author
