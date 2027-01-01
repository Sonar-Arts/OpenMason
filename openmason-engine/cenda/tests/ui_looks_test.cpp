// The looks of mason/paint.h against the Java painters they replace: every line of fixtures/ui/looks.txt (written by them before they went)
// is a call with its arguments, the hash of its picture on a 200 x 120 surface, and what it answered.
//
//   kind <tab> hash <tab> answers <tab> arguments: floats as their bits, colours and numbers in hex, texts last
#include "mason/paint.h"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace {

int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

constexpr int kWidth = 200, kHeight = 120;

// Glyphs and curves are the same only where the goldens were made: FreeType, and Skia's x86 rasterizer.
#if defined(__linux__) && defined(__x86_64__)
constexpr bool kSameHere = true;
#else
constexpr bool kSameHere = false;
#endif

std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> out(1);
    for (const char c : line) {
        if (c == '\t') out.emplace_back();
        else out.back() += c;
    }
    return out;
}

struct Arguments {
    std::vector<std::string> parts;
    std::size_t at = 3;
    std::string text() { return at < parts.size() ? parts[at++] : ""; }
    uint32_t bits() { return static_cast<uint32_t>(std::strtoul(text().c_str(), nullptr, 16)); }
    int32_t number() { return static_cast<int32_t>(bits()); }
    float real() { return std::bit_cast<float>(bits()); }
};

mp_object* font(int32_t face, float size) {
    static std::map<std::pair<int32_t, float>, mp_object*> known;
    mp_object*& f = known[{face, size}];
    if (f == nullptr) {
        std::ifstream in(std::string(UI_PAINT_FONTS) + (face == 0 ? "/Minecraft.ttf" : "/JetBrainsMono-Regular.ttf"), std::ios::binary);
        const std::vector<char> bytes{std::istreambuf_iterator<char>(in), {}};
        mp_object* const typeface = mp_typeface_from_data(reinterpret_cast<const uint8_t*>(bytes.data()), static_cast<int64_t>(bytes.size()));
        f = mp_font_create(typeface, size);
        mp_object_destroy(typeface);
        CHECK(f != nullptr);
    }
    return f;
}
// As the game's font cache rounds sizes: to half pixels.
mp_object* scaled_font(float size, float scale) { return font(0, std::floor(std::max(6.0f, size * scale) * 2 + 0.5f) / 2); }

int32_t length(const std::string& s) { return static_cast<int32_t>(s.size()); }

// Draws the line's call; its answers.
std::vector<float> draw(mp_surface* s, const std::string& kind, Arguments& a) {
    const auto box = [&](float(&out)[4]) { for (float& v : out) v = a.real(); };
    float r[4];
    if (kind == "stone") {
        box(r);
        const float radius = a.real();
        uint32_t colors[7];
        for (uint32_t& c : colors) c = a.bits();
        mp_draw_stone(s, r, radius, colors);
    } else if (kind == "hud") {
        box(r);
        const uint32_t accent = a.bits();
        mp_draw_hud_frame(s, r, accent, a.real());
    } else if (kind == "veil") {
        box(r);
        mp_draw_hud_veil(s, r, a.real());
    } else if (kind == "symbol") {
        const int32_t symbol = a.number();
        box(r);
        mp_draw_symbol(s, symbol, r, a.bits());
    } else if (kind == "label") {
        const int32_t face = a.number();
        const mp_object* const f = font(face, a.real());
        const int32_t effect = a.number(), align = a.number();
        const uint32_t color = a.bits(), shadow = a.bits();
        const float x = a.real(), y = a.real(), outline = a.real();
        const std::string text = a.text();
        mp_draw_label(s, text.data(), length(text), x, y, f, color, effect == MP_TEXT_SHADOW ? 0 : align, effect, shadow, outline);
        return {mp_label_width(f, text.data(), length(text))};
    } else if (kind == "badge") {
        mp_badge b{};
        for (float* v : {&b.x, &b.y, &b.width, &b.height, &b.scale, &b.font_size}) *v = a.real();
        b.fill = a.bits();
        b.ink = a.bits();
        b.outlined = a.number();
        b.outline = a.bits();
        b.dot = a.bits();
        const std::string text = a.text(), behind = a.text(), both = text + behind;
        const mp_object* const f = scaled_font(b.font_size, b.scale);
        mp_draw_badge(s, f, &b, both.data(), length(text), length(behind));
        return {mp_badge_width(f, &b, both.data(), length(text), length(behind))};
    } else if (kind == "button") {
        box(r);
        const float scale = a.real(), size = a.real();
        const int32_t state = a.number();
        const std::string text = a.text();
        mp_draw_button(s, scaled_font(size, scale), r, scale, state, text.data(), length(text));
    } else if (kind == "stat") {
        box(r);
        const float scale = a.real();
        const std::string label = a.text(), value = a.text(), both = label + value;
        mp_draw_stat_row(s, scaled_font(14, scale), r, scale, both.data(), length(label), length(value));
    } else if (kind == "vignettes") {
        const float w = a.real(), h = a.real();
        std::vector<uint32_t> colors(static_cast<std::size_t>(a.number()));
        std::vector<float> peaks(colors.size()), inner(colors.size());
        for (std::size_t i = 0; i < colors.size(); ++i) {
            colors[i] = a.bits();
            peaks[i] = a.real();
            inner[i] = a.real();
        }
        mp_draw_vignettes(s, w, h, colors.data(), peaks.data(), inner.data(), static_cast<int32_t>(colors.size()));
        mp_cap_vignettes(peaks.data(), static_cast<int32_t>(peaks.size()));
        return peaks;
    } else if (kind == "letterbox") {
        const float w = a.real(), h = a.real(), amount = a.real(), fraction = a.real();
        mp_draw_letterbox(s, w, h, amount, fraction, a.bits());
        return {mp_letterbox_height(h, amount, fraction)};
    } else {
        std::fprintf(stderr, "unknown kind %s\n", kind.c_str());
        ++failures;
    }
    return {};
}

// Of 0xRRGGBBAA pixels, premultiplied, byte by byte.
uint32_t hash_of(mp_surface* s) {
    int32_t bgra = 0;
    mp_surface_info(s, nullptr, nullptr, nullptr, &bgra);
    std::vector<uint8_t> px(kWidth * kHeight * 4);
    mp_surface_read_pixels(s, px.data(), static_cast<int64_t>(px.size()));
    uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < px.size(); i += 4) {
        for (const std::size_t c : {bgra != 0 ? 2u : 0u, 1u, bgra != 0 ? 0u : 2u, 3u}) h = (h ^ px[i + c]) * 0x01000193u;
    }
    return h;
}

// Nothing to draw with, nothing to draw: no picture and no crash.
void nothing() {
    mp_surface* const s = mp_raster_create(kWidth, kHeight);
    const uint32_t before = hash_of(s);
    const float r[4] = {10, 10, 50, 20};
    mp_badge b{10, 10, 0, 20, 1, 12, 0xFFFFFFFF, 0, 0, 0, 0};
    mp_draw_badge(s, nullptr, &b, nullptr, 0, 0);
    mp_draw_stat_row(s, nullptr, r, 1, "ab", 1, 1);
    mp_draw_label(s, "a", 1, 10, 10, nullptr, 0xFFFFFFFF, 0, MP_TEXT_PLAIN, 0, 0);
    mp_draw_symbol(s, -1, r, 0xFFFFFFFF);
    mp_draw_symbol(s, MP_HAND_POINT + 1, r, 0xFFFFFFFF);
    mp_draw_vignettes(s, 100, 100, nullptr, nullptr, nullptr, 0);
    CHECK(hash_of(s) == before && mp_label_width(nullptr, "a", 1) == 0);
    b.width = 30;
    CHECK(mp_badge_width(nullptr, &b, nullptr, 0, 0) == 20);  // a circle at least
    mp_draw_button(s, nullptr, r, 1, MP_BUTTON_LIT, "a", 1);  // the stone without its text
    CHECK(hash_of(s) != before);
    mp_surface_destroy(s);
}

}  // namespace

int main() {
    nothing();
    std::ifstream in(UI_LOOKS_FIXTURE, std::ios::binary);
    mp_surface* const s = mp_raster_create(kWidth, kHeight);
    std::map<std::string, int> cases, wrong;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        Arguments a{split(line)};
        const std::string kind = a.parts[0];
        mp_surface_clear(s, 0xFF203040u);
        std::string answers;
        for (const float v : draw(s, kind, a)) {
            char hex[12];
            std::snprintf(hex, sizeof hex, "%x", std::bit_cast<uint32_t>(v));
            answers += (answers.empty() ? "" : " ") + std::string(hex);
        }
        ++cases[kind];
        const bool fonts = kind == "label" || kind == "badge";
        const bool same_answers = answers == a.parts[2] || (fonts && !kSameHere);
        const bool same_picture = !kSameHere || hash_of(s) == static_cast<uint32_t>(std::strtoul(a.parts[1].c_str(), nullptr, 16));
        if (same_answers && same_picture) continue;
        if (++wrong[kind] <= 3) std::fprintf(stderr, "%s: %s: answers %s\n", same_picture ? "answers" : "picture", line.c_str(), answers.c_str());
    }
    mp_surface_destroy(s);
    CHECK(cases.size() == 10 && cases["label"] > 40 && cases["symbol"] >= 21);
    for (const auto& [kind, count] : cases) std::printf("%-10s %3d cases, %d wrong\n", kind.c_str(), count, wrong[kind]);
    for (const auto& [kind, count] : wrong) failures += count;
    if (failures != 0) return 1;
    std::puts("ui_looks: ok");
    return 0;
}
