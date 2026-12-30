// FX bindings of an asset against the FX that a project knows (fx/fx_catalog.hpp). The Java editor's FxBindingsEditor without its window.
#pragma once

#include "asset/asset_state.hpp"
#include "fx/fx_catalog.hpp"

namespace mason::editor::asset {

// Why it cannot be written, whatever the project knows, or a value of the wrong kind for the FX. "" = nothing. catalog: may be null.
std::string fx_problem(const AssetState& s, std::size_t row, const fx::FxCatalog* catalog);
// An FX or a parameter nobody knows: the game may have it.
std::vector<std::string> fx_warnings(const AssetState& s, std::size_t row, const fx::FxCatalog& catalog);

}  // namespace mason::editor::asset
