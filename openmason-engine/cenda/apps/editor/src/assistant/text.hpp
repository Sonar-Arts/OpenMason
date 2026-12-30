// Text as the Java editor counts it: in UTF-16. Its limits are in such units, and both editors are to cut at the same place.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace mason::editor::assistant {

std::size_t utf16_length(std::string_view utf8);
// The first units, or the last ones; never half a character.
std::string_view first_units(std::string_view utf8, std::size_t units);
std::string_view last_units(std::string_view utf8, std::size_t units);

std::string_view trimmed(std::string_view s);        // at both ends
std::string_view trimmed_left(std::string_view s);
std::string_view trimmed_right(std::string_view s);
bool blank(std::string_view s);

std::string grouped(long long number);  // "262,144"

// For Dear ImGui, whose font only has ASCII: arrows, dashes and quotes as somebody would type them, "?" for the rest.
std::string ascii(std::string_view utf8);
// Cut after `units`, and how much is missing: " ...[+120 chars]".
std::string clipped(std::string_view utf8, std::size_t units);

}  // namespace mason::editor::assistant
