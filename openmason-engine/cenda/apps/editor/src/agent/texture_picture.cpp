#include "agent/texture_picture.hpp"

#include "agent/args.hpp"
#include "core/embedded.hpp"
#include "core/files.hpp"
#include "paint/palette.hpp"
#include "paint/texture_document.hpp"

#include "import/import_internal.hpp"  // encode_png

#include <algorithm>

namespace mason::editor::agent {

using paint::alpha, paint::blue, paint::green, paint::pack, paint::red;
using paint::Box;
using paint::Color;
using paint::Pixels;

namespace {

constexpr int kLeast = 64, kMost = 2048, kUsualPixel = 40, kRuler = 44;
constexpr int kLeastForLines = 6;  // below it lines would hide the pixels
constexpr Color kLight = pack(0xC4, 0xC4, 0xC4, 255), kDark = pack(0x9A, 0x9A, 0x9A, 255), kRulerBack = pack(0x1E, 0x1E, 0x24, 255), kRulerText = pack(0xF0, 0xF0, 0xF0, 255),
                kLine = pack(0, 0, 0, 0x55), kStrongLine = pack(0, 0xB4, 0xFF, 0xD0);

Color over(Color c, Color back) {
    const int a = alpha(c);
    if (a == 255) return c;
    if (a == 0) return back;
    const auto mix = [&](int s, int d) { return (s * a + d * (255 - a) + 127) / 255; };
    return pack(mix(red(c), red(back)), mix(green(c), green(back)), mix(blue(c), blue(back)), 255);
}

// How Java's own drawing does the same.
int times(int a, int b) { return static_cast<int>((static_cast<unsigned>(a * b) * 0x10101u + 0x800000u) >> 24); }
Color drawn_over(Color c, int cover, Color back) {
    const auto mix = [&](int s, int d) { return times(cover, s) + times(255 - cover, d); };
    return pack(mix(red(c), red(back)), mix(green(c), green(back)), mix(blue(c), blue(back)), 255);
}

// On nothing: what is not opaque goes through its share of the colour and back, and loses a little there.
Color drawn_on_nothing(Color c) {
    const int a = alpha(c);
    if (a == 255) return c;
    if (a == 0) return paint::kTransparent;
    const unsigned scale = (0xFF000000u + static_cast<unsigned>(a) / 2) / static_cast<unsigned>(a);
    const auto part = [&](int v) {
        const int share = times(a, v);
        return share >= a ? 255 : static_cast<int>((static_cast<unsigned>(share) * scale + 0x800000u) >> 24);
    };
    return pack(part(red(c)), part(green(c)), part(blue(c)), a);
}

struct Canvas {
    int width, height;
    std::vector<Color> pixels;

    Canvas(int w, int h, Color c) : width(w), height(h), pixels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), c) {}
    Color& at(int x, int y) { return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; }
    void fill(const Box& b, Color c) {
        for (int y = b.y; y < b.y + b.h; ++y) {
            for (int x = b.x; x < b.x + b.w; ++x) at(x, y) = drawn_over(c, alpha(c), at(x, y));
        }
    }
    Pixels take() {
        Pixels out(width, height);
        out.replace(std::move(pixels));
        return out;
    }
};

Canvas enlarged(const Pixels& p, int factor, const CanvasPicture& o) {
    Canvas out(p.width() * factor, p.height() * factor, paint::kTransparent);
    const int cell = std::max(1, factor / 2);
    for (int y = 0; y < out.height; ++y) {
        for (int x = 0; x < out.width; ++x) {
            const Color c = p.at(x / factor, y / factor);
            using enum CanvasPicture::Behind;
            out.at(x, y) = o.behind == nothing ? c : over(c, o.behind == color ? o.color : (x / cell + y / cell) % 2 == 0 ? kLight : kDark);
        }
    }
    return out;
}

// The mean of all that lies under a pixel: java.awt.image.AreaAveragingScaleFilter, in its order, so that floats round the same.
Canvas shrunk(Canvas& from, int longest) {
    const int w = from.width, h = from.height;
    const auto side = [&](int n) { return std::max(1, paint::java_round(static_cast<float>(n) * static_cast<float>(longest) / static_cast<float>(std::max(w, h)))); };
    Canvas out(side(w), side(h), paint::kTransparent);
    struct Sum {
        float a = 0, r = 0, g = 0, b = 0;
    };
    std::vector<Sum> sums(static_cast<std::size_t>(out.width));
    const auto put_row = [&](int y) {
        const float all = static_cast<float>(w) * static_cast<float>(h);
        for (int x = 0; x < out.width; ++x) {
            const Sum& s = sums[static_cast<std::size_t>(x)];
            const int a = std::clamp(paint::java_round(s.a / all), 0, 255);
            const float by = a > 0 && a < 255 ? s.a / 255 : all;
            const auto part = [&](float v) { return std::clamp(paint::java_round(v / by), 0, 255); };
            out.at(x, y) = drawn_on_nothing(pack(part(s.r), part(s.g), part(s.b), a));
        }
    };
    int to_y = 0, left_y = h;  // of the row that is summed up
    for (int y = 0; y < h; ++y) {
        for (int rest_y = out.height; rest_y > 0;) {
            const int amount_y = std::min(rest_y, left_y);
            int to_x = 0, left_x = w;
            for (int x = 0; x < w; ++x) {
                const Color c = from.at(x, y);
                const auto a = static_cast<float>(alpha(c));
                auto r = static_cast<float>(red(c)), g = static_cast<float>(green(c)), b = static_cast<float>(blue(c));
                if (alpha(c) != 255) {
                    const float scale = a / 255.0f;
                    r *= scale, g *= scale, b *= scale;
                }
                for (int rest_x = out.width; rest_x > 0;) {
                    const int amount_x = std::min(rest_x, left_x);
                    const float by = static_cast<float>(amount_x) * static_cast<float>(amount_y);
                    Sum& s = sums[static_cast<std::size_t>(to_x)];
                    s.a += by * a, s.r += by * r, s.g += by * g, s.b += by * b;
                    rest_x -= amount_x;
                    if ((left_x -= amount_x) == 0) ++to_x, left_x = w;
                }
            }
            rest_y -= amount_y;
            if ((left_y -= amount_y) == 0) {
                put_row(to_y++);
                sums.assign(sums.size(), {});
                left_y = h;
            }
        }
    }
    return out;
}

// The digits, 10 to 18 pixels high: how much of each pixel they cover, in icons/ruler-digits.png.
class Digits {
public:
    explicit Digits(int height) : row_(std::clamp(height, 10, 18) - 10) {}

    int ascent() const { return kAscent[row_]; }
    int width(int number) const { return kAdvance[row_] * static_cast<int>(std::to_string(number).size()); }
    void write(Canvas& on, int number, int x, int baseline) const {
        static const Pixels sheet = paint::read_picture(*embedded_file("/icons/ruler-digits.png"));
        for (const char c : std::to_string(number)) {
            for (int dy = 0; dy < kHeight; ++dy) {
                for (int dx = 0; dx < kWidth; ++dx) {
                    const int cover = red(sheet.at((c - '0') * kWidth + dx, row_ * kHeight + dy));
                    const int to_x = x + dx, to_y = baseline - kHeight + dy;
                    if (cover == 0 || to_x < 0 || to_y < 0 || to_x >= on.width || to_y >= on.height) continue;
                    on.at(to_x, to_y) = drawn_over(kRulerText, cover, on.at(to_x, to_y));
                }
            }
            x += kAdvance[row_];
        }
    }

private:
    static constexpr int kWidth = 10, kHeight = 13;
    static constexpr int kAscent[] = {11, 12, 13, 14, 15, 16, 18, 19, 20}, kAdvance[] = {6, 6, 7, 7, 8, 9, 9, 10, 10};
    int row_;
};

Canvas with_grid(Canvas& art, int w, int h, int factor) {
    Canvas out(art.width + kRuler, art.height + kRuler, kRulerBack);
    for (int y = 0; y < art.height; ++y) {
        for (int x = 0; x < art.width; ++x) out.at(x + kRuler, y + kRuler) = drawn_over(art.at(x, y), alpha(art.at(x, y)), kRulerBack);
    }
    if (factor >= kLeastForLines) {
        for (int x = 1; x < w; ++x) {
            if (x % 8 != 0) out.fill({kRuler + x * factor, kRuler, 1, art.height}, kLine);
        }
        for (int y = 1; y < h; ++y) {
            if (y % 8 != 0) out.fill({kRuler, kRuler + y * factor, art.width, 1}, kLine);
        }
    }
    for (int x = 8; x < w; x += 8) out.fill({kRuler + x * factor - 1, kRuler, 2, art.height}, kStrongLine);
    for (int y = 8; y < h; y += 8) out.fill({kRuler, kRuler + y * factor - 1, art.width, 2}, kStrongLine);

    const Digits digits(paint::java_round(static_cast<float>(factor) * 0.5f));
    const int need = std::max(digits.width(std::max(w, h) - 1) + 6, digits.ascent() + 4);
    int step = 1;  // so that they do not meet
    while (step * factor < need) step *= 2;
    for (int x = 0; x < w; x += step) digits.write(out, x, kRuler + x * factor + factor / 2 - digits.width(x) / 2, (kRuler + digits.ascent()) / 2);
    for (int y = 0; y < h; y += step) digits.write(out, y, (kRuler - digits.width(y)) / 2, kRuler + y * factor + factor / 2 + digits.ascent() / 2 - 1);
    return out;
}

}  // namespace

CanvasPicture CanvasPicture::of(const Value& args) {
    CanvasPicture o;
    o.size = int_or(args, "max_size", o.size);
    o.grid = flag_or(args, "grid", false);
    const std::string given = text_of(args, "background").value_or("checker");
    std::string b = lower(given);
    const auto from = b.find_first_not_of(" \t\r\n"), to = b.find_last_not_of(" \t\r\n");
    b = b.substr(from, to - from + 1);
    if (b == "checker") return o;
    if (b == "transparent" || b == "none") return o.behind = Behind::nothing, o;
    if (b.starts_with('#')) b.erase(0, 1);
    if (b.size() != 6 || b.find_first_not_of("0123456789abcdef") != std::string::npos) {
        throw Refusal("background must be 'checker', 'transparent' or '#rrggbb', got '" + given + "'");
    }
    o.behind = Behind::color, o.color = paint::from_hex(b);
    return o;
}

Pixels CanvasPicture::draw(const Pixels& texture) const {
    const int w = texture.width(), h = texture.height(), longest = std::max(w, h), wanted = std::clamp(size, kLeast, kMost);
    const int target = longest <= wanted ? std::max(wanted, std::min(kMost, longest * kUsualPixel)) : wanted;
    const int factor = (target - (grid ? kRuler : 0)) / longest;
    Canvas art = enlarged(texture, std::max(1, factor), *this);
    if (factor < 1) return longest <= wanted ? art.take() : shrunk(art, wanted).take();
    return grid ? with_grid(art, w, h, factor).take() : art.take();
}

std::string CanvasPicture::png(const Pixels& texture) const {
    const Pixels p = draw(texture);
    if (behind == Behind::nothing) return paint::write_png(p);
    std::vector<unsigned char> rgb;
    rgb.reserve(p.all().size() * 3);
    for (const Color c : p.all()) {
        for (const int v : {red(c), green(c), blue(c)}) rgb.push_back(static_cast<unsigned char>(v));
    }
    const auto png = cenda::omformat::import::detail::encode_png(rgb.data(), p.width(), p.height(), 3);
    return {reinterpret_cast<const char*>(png.data()), png.size()};
}

}  // namespace mason::editor::agent
