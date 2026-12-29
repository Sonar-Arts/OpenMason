// The engine's own effects and systems: what a new document begins with, and what an emitter can be made from.
#pragma once

#include "fx/names.hpp"

#include <vector>

namespace mason::editor::fx {

struct Presets {
    std::vector<omfx::Effect> effects;
    std::vector<omfx::Document> systems;

    static const Presets& get();
    std::vector<std::string> names() const;  // the systems', then the effects'
    const omfx::Effect* effect(std::string_view name) const;
    // A system, or an effect with one emitter that plays it. Throws std::invalid_argument for a name that is neither.
    omfx::Document document(const std::string& name) const;
    omfx::Document playing(const omfx::Effect& e) const;  // the effect alone, also where a system has the same name
    const omfx::Effect& require_effect(const std::string& name) const;
};

}  // namespace mason::editor::fx
