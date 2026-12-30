#include "script/command.hpp"

#include "agent/json_text.hpp"
#include "value.hpp"  // the UI runtime's: numbers as Java writes them

#include <algorithm>

namespace mason::editor::script {

bool blank(std::string_view s) { return s.find_first_not_of(" \t\r\n\f\v") == std::string_view::npos; }

std::string trimmed(std::string_view s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= ' ') s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= ' ') s.remove_suffix(1);
    return std::string(s);
}

std::string upper(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
    return out;
}

std::string shown(float number) { return ui::java_text(number); }
Value numbers(const Ints& all) { return Array(all.begin(), all.end()); }
Value number(float n) { return agent::exact(n); }
Value numbers(std::span<const float> all) { return agent::exact(all); }

}  // namespace mason::editor::script
