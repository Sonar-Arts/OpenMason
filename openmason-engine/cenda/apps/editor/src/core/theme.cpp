#include "core/theme.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mason::editor {

namespace {

std::vector<float> numbers(const std::string& what, const Value& v, std::size_t low, std::size_t high, double max) {
    std::vector<float> out;
    if (const Array* a = v.array()) {
        for (const Value& e : *a) {
            if (!e.is_number()) throw std::invalid_argument(what + " holds something that is no number");
            out.push_back(static_cast<float>(e.as_number(0)));
        }
    } else if (v.is_number()) {
        out.push_back(static_cast<float>(v.as_number(0)));
    }
    if (out.size() < low || out.size() > high) {
        throw std::invalid_argument(what + " needs " + std::to_string(low) + (low == high ? "" : " to " + std::to_string(high)) +
                                    " numbers");
    }
    for (const float f : out) {
        if (!(f >= 0 && static_cast<double>(f) <= max)) throw std::invalid_argument(what + " is out of range");
    }
    return out;
}

}  // namespace

Theme Theme::from_json(const Value& json) {
    Theme t{json["id"].as_string(), json["name"].as_string(), json["description"].as_string(), {}, {}, {}};
    if (t.id.empty() || t.name.empty()) throw std::invalid_argument("a theme needs an id and a name");
    if (const Object* colors = json["colors"].object()) {
        for (const auto& [name, v] : *colors) {
            const auto c = numbers("theme colour " + name, v, 3, 4, 1);
            t.colors[name] = {c[0], c[1], c[2], c.size() == 4 ? c[3] : 1.f};
        }
    }
    if (const Object* sizes = json["sizes"].object()) {
        for (const auto& [name, v] : *sizes) t.sizes[name] = numbers("theme size " + name, v, 1, 2, 1000);
    }
    if (const Object* status = json["status"].object()) {
        for (const auto& [name, v] : *status) {
            const auto c = numbers("status colour " + name, v, 3, 3, 1);
            t.status[name] = {c[0], c[1], c[2]};
        }
    }
    return t;
}

Density density_from(std::string_view id) {
    const auto it = std::ranges::find(kDensities, id, &DensityInfo::id);
    return it == std::end(kDensities) ? Density::normal : static_cast<Density>(it - std::begin(kDensities));
}

}  // namespace mason::editor
