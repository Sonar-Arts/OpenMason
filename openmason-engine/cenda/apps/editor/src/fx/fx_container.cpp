#include "fx/fx_container.hpp"

#include "fx/fx_document.hpp"

namespace mason::editor::fx {

namespace {

omfx::Container described(const FxContainer& c, const std::string& name_space) {
    omfx::Container out{c.extension, name_space, {}};
    for (const auto& [key, v] : c.manifest) {
        omfx::Container::Constant constant = v.as_string();
        if (const bool* b = v.boolean()) constant = *b;
        else if (v.is_integer()) constant = std::int64_t{v.as_integer(0)};
        else if (v.is_number()) constant = v.as_number(0);
        out.manifest.emplace_back(key, std::move(constant));
    }
    return out;
}

}  // namespace

omfx::Bytes write_container(const FxContainer& c, const omfx::Document& d, const std::string& name_space) {
    return omfx::write_container(described(c, name_space), d);
}

ShippedFx read_container(const FxContainer& c, std::span<const std::byte> file) { return omfx::read_container(described(c, ""), file, check_effect); }

}  // namespace mason::editor::fx
