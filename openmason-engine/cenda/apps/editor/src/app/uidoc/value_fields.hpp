// Fields for the values of a UI document, as the inspector has them: the Java editor's ValueFields. Each draws one field and says what happened. A value
// nobody set shows the one in effect, dim; writing over it sets it.
#pragma once

#include "value.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor::fields {

namespace ui = mason::ui;
using Maybe = std::optional<ui::Value>;

// What is set: nothing, a value, or different ones in what is chosen.
struct Authored {
    Maybe value;
    bool mixed = false;

    Authored() = default;
    Authored(Maybe v) : value(std::move(v)) {}
    static Authored differing() {
        Authored a;
        a.mixed = true;
        return a;
    }
    bool set() const { return value || mixed; }
};

struct Result {
    bool changed = false;
    Maybe value = {};    // with `changed`: none takes the declaration away
    bool ended = false;  // a drag or typing is over, and with it the step to undo
};

// A number with px or %, or "auto".
Result length(const std::string& id, const Authored& authored, const Maybe& effective, bool allow_auto, float width);
Result number(const std::string& id, const Authored& authored, const Maybe& effective, float speed, float min, float max, bool integer, float width);
Result unit(const std::string& id, const Authored& authored, const Maybe& effective, float width);  // 0 .. 1
Result boolean(const std::string& id, const Authored& authored, const Maybe& effective);
// tokens: the variables in reach, offered as var(--name).
Result color(const std::string& id, const Authored& authored, const Maybe& effective, const std::vector<std::string>& tokens, float width);
Result keyword(const std::string& id, const Authored& authored, const Maybe& effective, const std::vector<std::string>& options, float width);
Result asset(const std::string& id, const Authored& authored, const Maybe& effective, const std::vector<std::string>& ids, float width);
Result json(const std::string& id, const Authored& authored, float width);  // what is no JSON changes nothing
// Counts with Enter or when the field is left. Without `authored` the placeholder shows.
Result text(const std::string& id, const std::optional<std::string>& authored, const std::string& placeholder, float width,
            const std::function<Maybe(const std::string&)>& parse);

float number_in(const Maybe& length);  // of 12 or "50%"; else 0
struct Rgba {
    float r = 0, g = 0, b = 0, a = 0;
};
Rgba parse_hex(std::string_view hex);  // clear black for what is no colour
std::string to_hex(const Rgba& c);
std::string display(const Maybe& v);  // 12, 50%, {"a":1}
Maybe parse_loose(const std::string& text);  // a number, true or false, or the text; none for an empty one
std::string trimmed(std::string_view s);
std::optional<double> parse_number(std::string_view text);  // all of it

}  // namespace mason::editor::fields
