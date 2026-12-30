#include "agent/pixel_text.hpp"

#include "agent/args.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <limits>
#include <unordered_map>

namespace mason::editor::agent {

using paint::alpha, paint::blue, paint::green, paint::red;
using paint::Box;
using paint::Color;
using paint::Pixels;

namespace {

constexpr char kNothing = '.';
// In the order they are given out. Without what is easily taken for something else.
constexpr std::string_view kGlyphs = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz0123456789#@$%&*+=?!~^<>/";
static_assert(kGlyphs.size() == static_cast<std::size_t>(PixelTextOptions{}.colors));

int distance2(Color a, Color b) {
    const int r = red(a) - red(b), g = green(a) - green(b), bl = blue(a) - blue(b), al = alpha(a) - alpha(b);
    return r * r + g * g + bl * bl + al * al;
}

// Colours that share a glyph; `color` stands for them.
struct Cluster {
    Color color;
    int pixels, merged;
    char glyph = kNothing;
};
struct Clusters {
    std::vector<Cluster> all;  // the most frequent colour first
    std::unordered_map<Color, std::size_t> of;
    int opaque = 0;
};

Clusters cluster(const std::vector<Color>& pixels, const PixelTextOptions& o) {
    Clusters out;
    std::unordered_map<Color, int> counts;
    for (const Color c : pixels) {
        if (alpha(c) >= o.opaque) ++counts[c], ++out.opaque;
    }
    std::vector<std::pair<Color, int>> colors(counts.begin(), counts.end());
    std::ranges::sort(colors, [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : static_cast<std::int32_t>(a.first) < static_cast<std::int32_t>(b.first);  // Java's int
    });
    const auto near = static_cast<long long>(o.tolerance) * o.tolerance;
    for (const auto& [color, count] : colors) {
        const auto best = std::ranges::min_element(out.all, {}, [&](const Cluster& c) { return distance2(color, c.color); });
        const bool joins = best != out.all.end() && (distance2(color, best->color) <= near || static_cast<int>(out.all.size()) >= o.colors);
        out.of[color] = joins ? static_cast<std::size_t>(best - out.all.begin()) : out.all.size();
        if (joins) best->pixels += count, ++best->merged;
        else out.all.push_back({color, count, 0});
    }
    return out;
}

// Which gets which glyph: the first to those with the most pixels.
std::vector<const Cluster*> give_glyphs(std::vector<Cluster>& all) {
    std::vector<Cluster*> order;
    for (Cluster& c : all) order.push_back(&c);
    std::ranges::stable_sort(order, std::ranges::greater{}, &Cluster::pixels);
    for (std::size_t i = 0; i < order.size(); ++i) order[i]->glyph = kGlyphs[i];
    return {order.begin(), order.end()};
}

Array legend_of(const std::vector<const Cluster*>& order, int opaque) {
    Array out;
    for (const Cluster* const c : order) {
        out.push_back(Object{{"glyph", std::string(1, c->glyph)}, {"r", red(c->color)}, {"g", green(c->color)}, {"b", blue(c->color)}, {"a", alpha(c->color)},
                             {"hex", color_text(c->color)}, {"name", color_name(c->color)}, {"count", c->pixels},
                             {"percent", paint::java_round(c->pixels * 1000.0 / opaque) / 10.0}, {"merged", c->merged}});
    }
    return out;
}

using Rows = std::vector<std::string>;

// How many of the pairs on both sides of the middle are alike; a pair of nothing is none.
double mirrored(const Rows& rows, int w, int h, bool across) {
    int pairs = 0, alike = 0;
    for (int y = 0; y < (across ? h : h / 2); ++y) {
        for (int x = 0; x < (across ? w / 2 : w); ++x) {
            const char a = rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)];
            const char b = rows[static_cast<std::size_t>(across ? y : h - 1 - y)][static_cast<std::size_t>(across ? w - 1 - x : x)];
            if (a == kNothing && b == kNothing) continue;
            ++pairs;
            if (a == b) ++alike;
        }
    }
    return pairs ? paint::java_round(alike * 1000.0 / pairs) / 1000.0 : 1.0;
}

std::string with_rulers(const Rows& rows, const Box& in, bool rulers) {
    std::string out;
    const std::size_t label = std::to_string(in.y + in.h - 1).size();
    if (rulers) {
        if (in.x + in.w > 10) {
            out.append(label + 1, ' ');
            for (int x = in.x; x < in.x + in.w; ++x) out += x < 10 ? ' ' : static_cast<char>('0' + x / 10 % 10);
            out += '\n';
        }
        out.append(label + 1, ' ');
        for (int x = in.x; x < in.x + in.w; ++x) out += static_cast<char>('0' + x % 10);
        out += '\n';
    }
    for (int y = 0; y < in.h; ++y) {
        if (rulers) out += std::format("{:>{}}|", in.y + y, label);
        out += rows[static_cast<std::size_t>(y)] + '\n';
    }
    return out;
}

// "y3: A@2-5 B@6"
Array runs_of(const Rows& rows, const Box& in) {
    Array out;
    for (int y = 0; y < in.h; ++y) {
        const std::string& row = rows[static_cast<std::size_t>(y)];
        std::string line;
        for (std::size_t x = 0; x < row.size();) {
            const std::size_t from = x, end = std::min(row.find_first_not_of(row[from], from), row.size());
            x = end;
            if (row[from] == kNothing) continue;
            line += std::format(" {}@{}", row[from], in.x + static_cast<int>(from));
            if (end - from > 1) line += std::format("-{}", in.x + static_cast<int>(end) - 1);
        }
        out.push_back(std::format("y{}:{}", in.y + y, line.empty() ? " (empty)" : line));
    }
    return out;
}

// Every pixel as it is, whatever shares a glyph.
Array hex_of(const std::vector<Color>& pixels, const Box& in, int opaque) {
    Array out;
    for (int y = 0; y < in.h; ++y) {
        std::string line = std::format("y{}|", in.y + y);
        for (int x = 0; x < in.w; ++x) {
            const Color c = pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(in.w) + static_cast<std::size_t>(x)];
            line += (x ? " " : "") + (alpha(c) < opaque ? "......" : color_text(c).substr(1));
        }
        out.push_back(std::move(line));
    }
    return out;
}

// ---- Text to pixels

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= ' ') s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= ' ') s.remove_suffix(1);
    return s;
}

template <typename T>
T number_from(std::string_view text, int base) {  // Java's parseInt and parseLong
    T v = 0;
    std::string_view s = text;
    if (s.size() > 1 && s[0] == '+' && s[1] != '-') s.remove_prefix(1);
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), v, base);
    if (s.empty() || error != std::errc{} || end != s.data() + s.size()) {
        throw Refusal("For input string: \"" + std::string(text) + "\"" + (base == 10 ? "" : " under radix " + std::to_string(base)));
    }
    return v;
}

// The characters of UTF-8; one that Java counts as two has a 0 behind it, so that columns are the same.
std::u32string columns(std::string_view s) {
    std::u32string out;
    for (std::size_t i = 0; i < s.size();) {
        const auto lead = static_cast<unsigned char>(s[i]);
        const std::size_t bytes = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        char32_t c = bytes == 1 ? lead : lead & (0xFFu >> (bytes + 1));
        for (std::size_t k = 1; k < bytes && i + k < s.size(); ++k) c = c << 6 | (static_cast<unsigned char>(s[i + k]) & 0x3Fu);
        out += c;
        if (bytes == 4) out += char32_t{0};
        i += bytes;
    }
    return out;
}

std::string utf8(char32_t c) {
    if (c < 0x80) return {static_cast<char>(c)};
    if (c < 0x800) return {static_cast<char>(0xC0 | c >> 6), static_cast<char>(0x80 | (c & 0x3F))};
    if (c < 0x10000) return {static_cast<char>(0xE0 | c >> 12), static_cast<char>(0x80 | (c >> 6 & 0x3F)), static_cast<char>(0x80 | (c & 0x3F))};
    return "?";  // half of it, as Java shows it
}

std::unordered_map<char32_t, Color> legend_from(const Value& args) {
    const auto given = text_map_of(args, "legend");
    if (!given) throw Refusal("Missing required object argument: legend");
    std::unordered_map<char32_t, Color> out;
    for (const auto& [key, color] : *given) {
        const std::u32string glyph = columns(key);
        if (glyph.size() != 1 || glyph[0] == U'.') throw Refusal("Legend keys must be single non-'.' characters: '" + key + "'");
        out[glyph[0]] = color_from(color);
    }
    return out;
}

}  // namespace

PixelTextOptions PixelTextOptions::of(const Value& args) {
    PixelTextOptions o;
    const int most = o.colors;
    o.tolerance = int_or(args, "tolerance", o.tolerance);
    o.colors = int_or(args, "max_colors", o.colors);
    o.opaque = int_or(args, "alpha_threshold", o.opaque);
    o.runs = flag_or(args, "rle", o.runs);
    o.hex = flag_or(args, "hex", o.hex);
    o.rulers = flag_or(args, "rulers", o.rulers);
    if (o.tolerance < 0) throw Refusal("tolerance must be >= 0");
    if (o.colors < 1 || o.colors > most) throw Refusal("max_colors must be in [1, " + std::to_string(most) + "]");
    if (o.opaque < 0 || o.opaque > 255) throw Refusal("alpha_threshold must be in [0, 255]");
    return o;
}

Box pixel_rect(const Value& args, int width, int height, std::string_view kind) {
    const auto r = ints_of(args, "rect");
    if (!r) return {0, 0, width, height};
    if (r->size() != 4) throw Refusal("rect must be [x,y,w,h]");
    const Box b{(*r)[0], (*r)[1], (*r)[2], (*r)[3]};
    if (b.w <= 0 || b.h <= 0 || b.x < 0 || b.y < 0 || b.w > width - b.x || b.h > height - b.y) {
        throw Refusal(std::format("rect {}x{} at ({},{}) exceeds the {}x{} {}", b.w, b.h, b.x, b.y, width, height, kind));
    }
    return b;
}

Value describe_pixels(const Pixels& pixels, const Box& in, const PixelTextOptions& options) {
    std::vector<Color> part;
    part.reserve(static_cast<std::size_t>(in.w) * static_cast<std::size_t>(in.h));
    for (int y = in.y; y < in.y + in.h; ++y) {
        for (int x = in.x; x < in.x + in.w; ++x) part.push_back(pixels.at(x, y));
    }
    Clusters colors = cluster(part, options);
    const std::vector<const Cluster*> order = give_glyphs(colors.all);

    Rows rows(static_cast<std::size_t>(in.h), std::string(static_cast<std::size_t>(in.w), kNothing));
    int left = in.w, top = in.h, right = -1, bottom = -1;
    for (int y = 0, i = 0; y < in.h; ++y) {
        for (int x = 0; x < in.w; ++x, ++i) {
            const Color c = part[static_cast<std::size_t>(i)];
            if (alpha(c) < options.opaque) continue;
            rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] = colors.all[colors.of[c]].glyph;
            left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
        }
    }
    // A pixel without a neighbour looks like dirt.
    constexpr std::size_t kMostOrphans = 40;  // numbers, two each
    int orphans = 0;
    Array some;
    const auto there = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < in.w && y < in.h && rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] != kNothing;
    };
    for (int y = 0; y < in.h; ++y) {
        for (int x = 0; x < in.w; ++x) {
            if (!there(x, y) || there(x - 1, y) || there(x + 1, y) || there(x, y - 1) || there(x, y + 1)) continue;
            ++orphans;
            if (some.size() < kMostOrphans) some.push_back(in.x + x), some.push_back(in.y + y);
        }
    }

    Fields out;
    out.add("x", in.x).add("y", in.y).add("width", in.w).add("height", in.h);
    out.add("opaquePixels", colors.opaque).add("transparentPixels", static_cast<int>(part.size()) - colors.opaque);
    out.add("distinctColors", static_cast<int>(colors.of.size())).add("legendSize", static_cast<int>(order.size()));
    if (right >= 0) out.add("opaqueBounds", Object{{"x", in.x + left}, {"y", in.y + top}, {"width", right - left + 1}, {"height", bottom - top + 1}});
    out.add("symmetry", Object{{"horizontal", mirrored(rows, in.w, in.h, true)}, {"vertical", mirrored(rows, in.w, in.h, false)}});
    out.add("orphanPixels", orphans).add("orphanSample", std::move(some));
    out.add("legend", legend_of(order, colors.opaque)).add("rows", Array(rows.begin(), rows.end())).add("grid", with_rulers(rows, in, options.rulers));
    if (options.runs) out.add("rle", runs_of(rows, in));
    if (options.hex) out.add("hexRows", hex_of(part, in, options.opaque));
    return out;
}

std::string color_name(Color c) {
    const float r = static_cast<float>(red(c)) / 255.0f, g = static_cast<float>(green(c)) / 255.0f, b = static_cast<float>(blue(c)) / 255.0f;
    const float high = std::max({r, g, b}), low = std::min({r, g, b}), light = (high + low) / 2.0f;
    float hue = 0, strong = 0;
    if (high != low) {
        const float span = high - low;
        strong = light > 0.5f ? span / (2.0f - high - low) : span / (high + low);
        hue = high == r ? (g - b) / span + (g < b ? 6.0f : 0.0f) : high == g ? (b - r) / span + 2 : (r - g) / span + 4;
        hue *= 60.0f;
    }
    const std::string kind = alpha(c) < 255 ? "translucent " : "";
    if (light >= 0.96f) return kind + "white";
    if (light <= 0.06f) return kind + "black";
    if (strong < 0.10f) return kind + (light < 0.3f ? "dark gray" : light > 0.7f ? "light gray" : "gray");
    std::string_view name = hue < 15 || hue >= 345 ? "red"
                            : hue < 45             ? "orange"
                            : hue < 70             ? "yellow"
                            : hue < 160            ? "green"
                            : hue < 200            ? "cyan"
                            : hue < 260            ? "blue"
                            : hue < 300            ? "purple"
                                                   : "pink";
    // What is warm and weak is brown or tan to somebody who looks at it.
    if ((name == "orange" || name == "yellow" || name == "red") && strong < 0.55f && light < 0.55f) name = "brown";
    else if (name == "orange" && light > 0.6f && strong < 0.6f) name = "tan";
    const bool muted = strong < 0.35f && name != "brown" && name != "tan";
    return kind + (light < 0.25f ? "dark " : light > 0.72f ? "light " : "") + (muted ? "muted " : "") + std::string(name);
}

std::string color_text(Color c) {
    return std::format("#{:02x}{:02x}{:02x}", red(c), green(c), blue(c)) + (alpha(c) == 255 ? "" : std::format("{:02x}", alpha(c)));
}

Color color_from(std::string_view text) {
    const std::string_view t = trimmed(text);
    if (t.starts_with('#')) {
        std::string hex(t.substr(1));
        if (hex.size() == 6) hex += "ff";
        if (hex.size() != 8) throw Refusal("Bad hex colour: " + std::string(text));
        const auto v = static_cast<std::uint64_t>(number_from<std::int64_t>(hex, 16));
        const auto part = [&](int shift) { return static_cast<int>(v >> shift & 0xFF); };
        return paint::pack(part(24), part(16), part(8), part(0));
    }
    std::vector<std::string_view> parts;
    for (std::string_view rest = t;;) {
        const std::size_t comma = rest.find(',');
        parts.push_back(rest.substr(0, comma));
        if (comma == std::string_view::npos) break;
        rest.remove_prefix(comma + 1);
    }
    while (parts.size() > 1 && parts.back().empty()) parts.pop_back();  // as Java splits
    if (parts.size() < 3 || parts.size() > 4) throw Refusal("Colour must be #rrggbb[aa] or r,g,b[,a]: " + std::string(text));
    std::array<int, 4> c{0, 0, 0, 255};
    for (std::size_t i = 0; i < parts.size(); ++i) c[i] = number_from<int>(trimmed(parts[i]), 10) & 0xFF;
    return paint::pack(c[0], c[1], c[2], c[3]);
}

std::vector<PixelWrite> pixel_grid(const Value& args) {
    const Value& given = args["rows"];
    if (!given.is_null() && !given.array()) throw Refusal("rows must be a string array");
    std::vector<std::string> rows;  // a blank one counts: it moves those below it
    for (const Value& row : given.array() ? *given.array() : Array()) {
        if (!row.string()) throw Refusal("rows must be a string array");
        rows.push_back(*row.string());
    }
    const auto legend = legend_from(args);
    const int left = int_or(args, "x", 0), top = int_or(args, "y", 0);
    const bool clears = flag_or(args, "clear_dots", false);
    std::vector<PixelWrite> out;
    for (std::size_t y = 0; y < rows.size(); ++y) {
        const std::u32string row = columns(rows[y]);
        for (std::size_t x = 0; x < row.size(); ++x) {
            const char32_t c = row[x];
            if (c == U' ' || (c == U'.' && !clears)) continue;
            const auto known = legend.find(c);
            if (c != U'.' && known == legend.end()) throw Refusal(std::format("Row {} col {}: glyph '{}' is not in the legend", y, x, utf8(c)));
            out.push_back({left + static_cast<int>(x), top + static_cast<int>(y), c == U'.' ? paint::kTransparent : known->second});
        }
    }
    return out;
}

std::vector<PixelWrite> pixel_list(const Value& args) {
    const Array* const a = args["pixels"].array();
    if (!a || a->size() % 6 != 0) throw Refusal("pixels must be a flat int array [x,y,r,g,b,a, ...] with length divisible by 6");
    std::vector<PixelWrite> out;
    out.reserve(a->size() / 6);
    for (std::size_t i = 0; i < a->size(); i += 6) {
        const auto at = [&](std::size_t k) { return int_at(*a, i + k, "pixels"); };
        const int x = at(0), y = at(1), r = at(2), g = at(3), b = at(4);
        out.push_back({x, y, paint::pack(r, g, b, at(5))});
    }
    return out;
}

Array rgba_list(const Pixels& pixels, const Box& in) {
    Array out;
    out.reserve(static_cast<std::size_t>(in.w) * static_cast<std::size_t>(in.h) * 4);
    for (int y = in.y; y < in.y + in.h; ++y) {
        for (int x = in.x; x < in.x + in.w; ++x) {
            const Color c = pixels.at(x, y);
            for (const int part : {red(c), green(c), blue(c), alpha(c)}) out.emplace_back(part);
        }
    }
    return out;
}

}  // namespace mason::editor::agent
