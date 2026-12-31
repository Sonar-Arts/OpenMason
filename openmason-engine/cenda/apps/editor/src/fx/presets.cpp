#include "fx/presets.hpp"

#include "omformat/omfx_wire.hpp"

#include "mason/particles.h"

#include <algorithm>
#include <memory>
#include <stdexcept>

namespace mason::editor::fx {

const Presets& Presets::get() {
    static const Presets presets = [] {
        const std::unique_ptr<mfx_bytes, void (*)(mfx_bytes*)> bytes(mfx_presets(), mfx_bytes_free);
        if (!bytes) throw std::runtime_error(mfx_last_error());
        const std::span data(reinterpret_cast<const std::byte*>(mfx_bytes_data(bytes.get())), static_cast<std::size_t>(mfx_bytes_size(bytes.get())));
        auto [effects, systems] = omfx::decode<std::pair<std::vector<omfx::Effect>, std::vector<omfx::Document>>>(data);
        return Presets{std::move(effects), std::move(systems)};
    }();
    return presets;
}

std::vector<std::string> Presets::names() const {
    std::vector<std::string> out;
    for (const omfx::Document& d : systems) out.push_back(d.system.name);
    for (const omfx::Effect& e : effects) out.push_back(e.name);
    return out;
}

const omfx::Effect* Presets::effect(std::string_view name) const {
    const auto it = std::ranges::find(effects, name, &omfx::Effect::name);
    return it == effects.end() ? nullptr : &*it;
}

const omfx::Effect& Presets::require_effect(const std::string& name) const {
    if (const omfx::Effect* e = effect(name)) return *e;
    std::string known;
    for (const std::string& n : names()) known += (known.empty() ? "" : ", ") + n;
    throw std::invalid_argument("no preset '" + name + "' (known: [" + known + "])");
}

omfx::Document Presets::document(const std::string& name) const {
    for (const omfx::Document& d : systems) {
        if (d.system.name == name) return d;
    }
    return playing(require_effect(name));
}

omfx::Document Presets::playing(const omfx::Effect& e) const {
    for (const omfx::SubEmitter& s : e.sub_emitters) require_effect(s.effect);
    return omfx::playing(e, omfx::default_burst(e), effects);
}

}  // namespace mason::editor::fx
