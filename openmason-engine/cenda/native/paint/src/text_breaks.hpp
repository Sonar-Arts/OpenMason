// Where a line of text may end (Unicode's line breaking, UAX #14), without ICU: its tables are ten megabytes, as much as the rest of this library.
// The rules are complete, the classes those of the scripts models and editors write: Latin, Greek, Cyrillic, Chinese, Japanese, Korean,
// symbols and emoji. Text without spaces between its words that needs a dictionary (Thai) only breaks at spaces.
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace mason::paint {

enum class LineBreak : uint8_t { none, may, must };
// One for every character and the end: whether a line may, or has to, end before it.
std::vector<LineBreak> line_breaks(std::u32string_view text);

}  // namespace mason::paint
