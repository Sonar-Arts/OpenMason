#include "agent/texture_palettes.hpp"

#include "agent/args.hpp"
#include "agent/pixel_text.hpp"
#include "agent/texture_desk.hpp"

#include <algorithm>

namespace mason::editor::agent {

using paint::Color;
using paint::Palettes;

namespace {

Value library(const Palettes& p) {
    Array all;
    for (const auto& palette : p.all()) {
        Array colors;
        for (const Color c : palette.colors) colors.push_back(color_text(c));
        all.push_back(Object{{"name", palette.name}, {"swatches", std::move(colors)}});
    }
    return Object{{"active", p.active().name}, {"palettes", std::move(all)}};
}

std::string names(const Palettes& p) {
    std::string out;
    for (const auto& palette : p.all()) out += (out.empty() ? "" : ", ") + palette.name;
    return out;
}

void need_palette(const Palettes& p, const std::string& name) {
    if (!std::ranges::contains(p.all(), name, &Palettes::Palette::name)) throw Refusal("No palette named '" + name + "' (palettes: " + names(p) + ")");
}

std::vector<Color> colors_of(const Value& args) {
    std::vector<Color> out;
    for (const std::string& c : texts_of(args, "colors")) out.push_back(color_from(c));
    return out;
}

class PaletteTools {
public:
    explicit PaletteTools(const Services& s) : main_(s.main), desk_(s.textures) {}

    Reply list() const {
        return main_.run([&] { return library(palettes()); });
    }

    Reply create(const Value& args) const {
        const std::string name = need_text(args, "name");
        std::optional<std::vector<Color>> colors;
        if (!args["colors"].is_null()) {
            colors.emplace();
            for (const Color c : colors_of(args)) {
                if (!std::ranges::contains(*colors, c)) colors->push_back(c);
            }
        }
        return change([&](Palettes& p) {
            if (p.create(name, colors)) return library(p);
            const auto from = name.find_first_not_of(" \t\r\n"), to = name.find_last_not_of(" \t\r\n");
            throw Refusal("A palette named '" + name.substr(from, to - from + 1) + "' already exists (palettes: " + names(p) + ")");
        });
    }

    Reply activate(const Value& args) const {
        const std::string name = need_text(args, "name");
        return change([&](Palettes& p) {
            need_palette(p, name);
            p.activate(name);
            return library(p);
        });
    }

    Reply add(const Value& args) const {
        if (texts_of(args, "colors").empty()) throw Refusal("colors must be a non-empty list");
        const std::vector<Color> given = colors_of(args);
        return change([&](Palettes& p) -> Value {
            std::vector<Color> colors = p.colors();
            const std::size_t before = colors.size();
            Array skipped;
            for (const Color c : given) {
                if (std::ranges::contains(colors, c)) skipped.push_back(color_text(c));
                else colors.push_back(c);
            }
            const int added = static_cast<int>(colors.size() - before);
            if (added) p.replace_all(std::move(colors));
            return Object{{"added", added}, {"skippedDuplicates", std::move(skipped)}, {"library", library(p)}};
        });
    }

    Reply erase(const Value& args) const {
        const auto index = args["index"].is_null() ? std::nullopt : std::optional(need_int(args, "index"));
        const auto text = text_of(args, "color");
        if (index.has_value() == text.has_value()) throw Refusal("Give exactly one of index or color");
        const Color color = text ? color_from(*text) : paint::kTransparent;
        return change([&](Palettes& p) -> Value {
            std::vector<Color> colors = p.colors();
            const int before = static_cast<int>(colors.size());
            if (index && (*index < 0 || *index >= before)) {
                throw Refusal("Swatch index " + std::to_string(*index) + " out of range (palette '" + p.active().name + "' has " + std::to_string(before) + " swatches)");
            }
            if (index) colors.erase(colors.begin() + *index);
            else if (std::erase(colors, color) == 0) throw Refusal("Color " + color_text(color) + " is not in palette '" + p.active().name + "'");
            const int removed = before - static_cast<int>(colors.size());
            p.replace_all(std::move(colors));
            return Object{{"removed", removed}, {"library", library(p)}};
        });
    }

    Reply remove(const Value& args) const {
        const auto given = text_of(args, "name");
        return change([&](Palettes& p) {
            const std::string name = given.value_or(p.active().name);
            need_palette(p, name);
            if (!p.remove(name)) throw Refusal("Can't delete '" + name + "': it is the only palette");
            return library(p);
        });
    }

private:
    const Palettes& palettes() const {
        if (!desk_) throw Refusal("Texture editor not initialized");
        return desk_->palettes();
    }
    template <typename F>
    Reply change(F what) const {
        return main_.run([&] {
            Palettes p = palettes();
            Value out = what(p);
            desk_->set_palettes(std::move(p));
            return out;
        });
    }

    MainThread& main_;
    TextureDesk* desk_;
};

}  // namespace

void handle_palettes(ToolGroup& g, const Services& s) {
    const PaletteTools p(s);
    g.handle("tex_palette_list", [p](const Value&) { return p.list(); });
    g.handle("tex_palette_create", [p](const Value& a) { return p.create(a); });
    g.handle("tex_palette_switch", [p](const Value& a) { return p.activate(a); });
    g.handle("tex_palette_add_swatches", [p](const Value& a) { return p.add(a); });
    g.handle("tex_palette_remove_swatch", [p](const Value& a) { return p.erase(a); });
    g.handle("tex_palette_delete", [p](const Value& a) { return p.remove(a); });
}

}  // namespace mason::editor::agent
