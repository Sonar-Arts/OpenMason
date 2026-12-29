#include "paint/palette.hpp"

#include "core/value.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>

namespace mason::editor::paint {
namespace {

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= ' ') s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= ' ') s.remove_suffix(1);
    return s;
}

std::optional<Color> color_of(std::string_view hex) {
    std::uint64_t v = 0;
    const auto [end, error] = std::from_chars(hex.data(), hex.data() + hex.size(), v, 16);
    if (hex.empty() || error != std::errc{} || end != hex.data() + hex.size()) return std::nullopt;
    return static_cast<Color>(v);
}

std::string eight_digits(Color c) {
    char text[9];
    std::snprintf(text, sizeof text, "%08X", c);
    return text;
}

std::string quoted(const std::string& s) { return write_json(Value(s)); }

}  // namespace

Color from_hsv(const Hsv& c, int alpha) {
    float h = std::fmod(c.h, 360.0f);
    if (h < 0) h += 360.0f;
    const float strong = c.v * c.s, m = c.v - strong;
    const float weak = strong * (1 - std::abs(std::fmod(h / 60.0f, 2.0f) - 1));
    const std::array<float, 3> rgb = h < 60    ? std::array{strong, weak, 0.0f}
                                     : h < 120 ? std::array{weak, strong, 0.0f}
                                     : h < 180 ? std::array{0.0f, strong, weak}
                                     : h < 240 ? std::array{0.0f, weak, strong}
                                     : h < 300 ? std::array{weak, 0.0f, strong}
                                               : std::array{strong, 0.0f, weak};
    const auto to = [&](float v) { return std::clamp(java_round((v + m) * 255), 0, 255); };
    return pack(to(rgb[0]), to(rgb[1]), to(rgb[2]), alpha);
}

Hsv to_hsv(Color c) {
    const float r = static_cast<float>(red(c)) / 255.0f, g = static_cast<float>(green(c)) / 255.0f, b = static_cast<float>(blue(c)) / 255.0f;
    const float high = std::max({r, g, b}), span = high - std::min({r, g, b});
    float h = 0;
    if (span > 0.00001f) {
        if (high == r) h = 60 * std::fmod((g - b) / span, 6.0f);
        else if (high == g) h = 60 * ((b - r) / span + 2);
        else h = 60 * ((r - g) / span + 4);
    }
    if (h < 0) h += 360;
    return {h, high > 0.00001f ? span / high : 0.0f, high};
}

std::string to_hex(Color c) {
    char text[9];
    std::snprintf(text, sizeof text, "%02X%02X%02X%02X", red(c), green(c), blue(c), alpha(c));
    return text;
}

Color from_hex(std::string_view text) {
    if (text.empty()) return kBlack;
    std::string hex(trimmed(text));
    if (hex.starts_with('#')) hex.erase(0, 1);
    if (hex.size() == 6) {
        hex += "FF";
    } else if (hex.size() < 8) {
        hex.resize(8, 'F');
        std::ranges::replace(hex, ' ', 'F');
    }
    std::array<int, 4> part{};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto v = color_of(std::string_view(hex).substr(i * 2, 2));
        if (!v) return kBlack;
        part[i] = static_cast<int>(*v);
    }
    return pack(part[0], part[1], part[2], part[3]);
}

std::vector<Color> read_colors(std::string_view text) {
    std::vector<Color> out;
    while (!text.empty()) {
        const std::size_t end = std::min(text.find(','), text.size());
        if (const auto c = color_of(trimmed(text.substr(0, end)))) out.push_back(*c);
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}

std::string write_colors(const std::vector<Color>& colors) {
    std::string out;
    for (const Color c : colors) out += (out.empty() ? "" : ",") + eight_digits(c);
    return out;
}

std::vector<Color> Palettes::db32() {
    static constexpr int kColors[32][3] = {
        {0, 0, 0},       {34, 32, 52},    {69, 40, 60},    {102, 57, 49},  {143, 86, 59},   {223, 113, 38},  {217, 160, 102}, {238, 195, 154},
        {251, 242, 54},  {153, 229, 80},  {106, 190, 48},  {55, 148, 110}, {75, 105, 47},   {82, 75, 36},    {50, 60, 57},    {63, 63, 116},
        {48, 96, 130},   {91, 110, 225},  {99, 155, 255},  {95, 205, 228}, {203, 219, 252}, {255, 255, 255}, {155, 173, 183}, {132, 126, 135},
        {105, 106, 106}, {89, 86, 82},    {118, 66, 138},  {172, 50, 50},  {217, 87, 99},   {215, 123, 186}, {143, 151, 74},  {138, 111, 48}};
    std::vector<Color> out;
    for (const auto& c : kColors) out.push_back(pack(c[0], c[1], c[2], 255));
    return out;
}

Palettes::Palettes() : all_{{kFirst, db32()}} {}

Palettes Palettes::read(const Preferences& from) {
    Palettes out;
    std::vector<Palette> all;
    const auto json = parse_json(from.text(pref::kPalettes));
    if (json) {
        if (const Object* names = (*json)["palettes"].object()) {
            for (const auto& [name, colors] : *names) {
                Palette p{name, {}};
                if (const Array* list = colors.array()) {
                    for (const Value& hex : *list) {
                        if (const auto c = color_of(hex.as_string())) p.colors.push_back(*c);
                    }
                }
                all.push_back(std::move(p));
            }
        }
    }
    if (all.empty()) {
        if (auto old = read_colors(from.text(pref::kOnePalette)); !old.empty()) all.push_back({kFirst, std::move(old)});
    }
    if (all.empty()) return out;
    out.all_ = std::move(all);
    if (json) {
        const std::string active = (*json)["active"].as_string(kFirst);
        const auto it = std::ranges::find(out.all_, active, &Palette::name);
        if (it != out.all_.end()) out.active_ = static_cast<std::size_t>(it - out.all_.begin());
    }
    return out;
}

void Palettes::write(Preferences& to) const {
    // On one line, as Java's.
    std::string out = "{\"active\":" + quoted(active().name) + ",\"palettes\":{";
    for (const Palette& p : all_) {
        out += (&p == &all_.front() ? "" : ",") + quoted(p.name) + ":[";
        for (std::size_t i = 0; i < p.colors.size(); ++i) out += (i ? ",\"" : "\"") + eight_digits(p.colors[i]) + "\"";
        out += "]";
    }
    to.set(pref::kPalettes, out + "}}");
}

bool Palettes::activate(std::string_view name) {
    const auto it = std::ranges::find(all_, name, &Palette::name);
    if (it == all_.end() || name == active().name) return false;
    active_ = static_cast<std::size_t>(it - all_.begin());
    chosen_ = -1;
    return true;
}

bool Palettes::create(std::string_view name, std::optional<std::vector<Color>> colors) {
    const std::string wanted(trimmed(name));
    if (wanted.empty() || std::ranges::find(all_, wanted, &Palette::name) != all_.end()) return false;
    all_.push_back({wanted, colors ? std::move(*colors) : db32()});
    active_ = all_.size() - 1;
    chosen_ = -1;
    return true;
}

bool Palettes::remove(std::string_view name) {
    const auto it = std::ranges::find(all_, name, &Palette::name);
    if (it == all_.end() || all_.size() <= 1) return false;
    const auto at = static_cast<std::size_t>(it - all_.begin());
    all_.erase(it);
    if (at == active_) active_ = 0, chosen_ = -1;
    else if (at < active_) --active_;
    return true;
}

void Palettes::add(Color c) {
    own().push_back(c);
    chosen_ = static_cast<int>(colors().size()) - 1;
}

void Palettes::replace(int i, Color c) {
    if (i >= 0 && i < static_cast<int>(colors().size())) own()[static_cast<std::size_t>(i)] = c;
}

void Palettes::erase(int i) {
    if (i < 0 || i >= static_cast<int>(colors().size())) return;
    own().erase(own().begin() + i);
    chosen_ = std::min(chosen_, static_cast<int>(colors().size()) - 1);
}

}  // namespace mason::editor::paint
