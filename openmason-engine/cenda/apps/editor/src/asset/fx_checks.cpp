#include "asset/fx_checks.hpp"

#include "asset/container.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace mason::editor::asset {

namespace {

std::string label(const FxBinding& b, std::size_t row) {
    const std::string event = trimmed(b.event);
    return "FX binding " + std::to_string(row + 1) + (event.empty() ? "" : " (" + event + ")");
}

std::string cannot_be_written(const FxBinding& b, std::size_t row) {
    if (trimmed(b.event).empty()) return label(b, row) + " has no event name.";
    if (trimmed(b.fx).empty()) return label(b, row) + " has no FX chosen.";
    const auto finite = [](float v) { return std::isfinite(v); };
    if (!std::ranges::all_of(b.offset, finite)) return label(b, row) + ": the offset must be finite numbers.";
    std::set<std::string> seen;
    for (std::size_t i = 0; i < b.params.size(); ++i) {
        const std::string name = trimmed(b.params[i].name);
        if (name.empty()) return label(b, row) + ": parameter " + std::to_string(i + 1) + " has no name.";
        if (!std::ranges::all_of(b.params[i].values, finite)) return label(b, row) + ": '" + name + "' must be a finite number.";
        if (!seen.insert(name).second) return label(b, row) + ": parameter '" + name + "' is set twice.";
    }
    return "";
}

}  // namespace

std::string fx_problem(const AssetState& s, std::size_t row, const fx::FxCatalog* catalog) {
    const FxBinding& b = s.fx[row];
    std::string why = cannot_be_written(b, row);
    const fx::FxCatalog::Entry* known = why.empty() && catalog != nullptr ? catalog->find(b.fx) : nullptr;
    if (known == nullptr) return why;
    for (const FxBinding::Param& p : b.params) {
        const fx::FxCatalog::Param* declared = known->param(trimmed(p.name));
        if (declared != nullptr && declared->components != p.components) {
            return label(b, row) + ": '" + declared->name + "' of " + known->id + " is a " + fx::FxCatalog::kind_name(declared->components) + ", the binding gives a " +
                   fx::FxCatalog::kind_name(p.components) + ".";
        }
    }
    return "";
}

std::vector<std::string> fx_warnings(const AssetState& s, std::size_t row, const fx::FxCatalog& catalog) {
    const FxBinding& b = s.fx[row];
    const std::string fx = trimmed(b.fx);
    if (fx.empty()) return {};
    const fx::FxCatalog::Entry* known = catalog.find(fx);
    if (known == nullptr) return {label(b, row) + ": '" + fx + "' is not an FX of this project or an engine preset; the game has to ship it."};
    std::vector<std::string> out;
    for (const FxBinding::Param& p : b.params) {
        const std::string name = trimmed(p.name);
        if (!name.empty() && known->param(name) == nullptr) out.push_back(label(b, row) + ": " + known->id + " has no parameter '" + name + "'.");
    }
    return out;
}

}  // namespace mason::editor::asset
