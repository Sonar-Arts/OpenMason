// What scripts are made of: commands on a model, on clips, on textures and on UI documents. Whoever drives them (the JSON op batch, Lua, one day C#)
// only translates. What a run did is noted as ops, so that any script can be replayed as a batch.
//
// Y is up, rotations are XYZ degrees, sizes are whole extents. Parts go by name or id; faces and vertices by their number in the part, from 0.
#pragma once

#include "core/value.hpp"
#include "view/camera.hpp"  // Vec3

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace mason::editor::script {

// A command that cannot be done, and what to do instead.
struct CommandError : std::runtime_error {
    explicit CommandError(const std::string& message, std::string what_to_do = {}) : std::runtime_error(message), hint(std::move(what_to_do)) {}
    std::string hint;
};

// The ops that have been done, each {"op": name, ...}.
class Trace {
public:
    void note(std::string_view op, Object fields) {
        fields.insert(fields.begin(), Field("op", op));
        ops_.emplace_back(std::move(fields));
    }
    const Array& ops() const { return ops_; }

private:
    Array ops_;
};

using Text = std::optional<std::string>;
using Whole = std::optional<int>;
using Number = std::optional<float>;
using Flag = std::optional<bool>;
using Vector = std::optional<Vec3>;
using Ints = std::vector<int>;

bool blank(std::string_view s);
std::string trimmed(std::string_view s);
std::string upper(std::string_view s);
std::string shown(float number);  // "0.5", "3.0": as numbers stand in messages
Value numbers(const Ints& all);
Value number(float n);  // the decimal number that is meant by it
Value numbers(std::span<const float> all);

}  // namespace mason::editor::script
