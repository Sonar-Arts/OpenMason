#include "ui_text_layout.hpp"

#include "ui_looks.hpp"

#include "include/core/SkFontMetrics.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <ranges>

namespace mason::ui {

namespace {

constexpr float kInfinite = std::numeric_limits<float>::infinity();

// Java's Character.isWhitespace.
bool is_space(char16_t c) {
    return (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x20) || c == 0x1680 || (c >= 0x2000 && c <= 0x200A && c != 0x2007)
        || c == 0x2028 || c == 0x2029 || c == 0x205F || c == 0x3000;
}

// "#rrggbb" or "#rrggbbaa" as ARGB. A sign may take the place of a digit, as in Java's parseLong.
std::optional<uint32_t> markup_color(std::string_view v) {
    if (!v.starts_with('#') || (v.size() != 7 && v.size() != 9)) return std::nullopt;
    const auto hex = [](std::string_view s) -> std::optional<int64_t> {
        if (s.starts_with('+') && !s.starts_with("+-")) s.remove_prefix(1);
        int64_t n = 0;
        const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n, 16);
        return error == std::errc() && end == s.data() + s.size() ? std::optional(n) : std::nullopt;
    };
    const auto rgb = hex(v.substr(1, 6)), a = v.size() == 9 ? hex(v.substr(7, 2)) : 0xFF;
    if (!rgb || !a) return std::nullopt;
    return static_cast<uint32_t>(*a) << 24 | static_cast<uint32_t>(*rgb);
}

}  // namespace

bool is_blank(std::string_view text) { return std::ranges::all_of(utf16(text), is_space); }

std::vector<TextSpan> parse_markup(std::string_view text) {
    std::vector<TextSpan> out;
    std::string pending;
    std::vector<uint32_t> colors;
    int bold = 0, italic = 0, underline = 0;
    const auto flush = [&] {
        if (pending.empty()) return;
        out.push_back({{colors.empty() ? std::nullopt : std::optional(colors.back()), bold > 0, italic > 0, underline > 0}, std::exchange(pending, {})});
    };
    // Applies a tag to what follows; false when it is literal text.
    const auto apply = [&](std::string_view tag) {
        const bool closes = tag.starts_with('/');
        const std::string_view name = tag.substr(closes ? 1 : 0);
        int* depth = name == "b" ? &bold : name == "i" ? &italic : name == "u" ? &underline : nullptr;
        const auto color = tag.starts_with("color=") ? markup_color(tag.substr(6)) : std::nullopt;
        const bool ends_color = tag == "/color" && !colors.empty();
        if (!(depth != nullptr ? !closes || *depth > 0 : color || ends_color)) return false;
        flush();
        if (depth != nullptr) *depth += closes ? -1 : 1;
        else if (color) colors.push_back(*color);
        else colors.pop_back();
        return true;
    };
    for (std::size_t i = 0; i < text.size(); i++) {
        if (text[i] == '\\' && i + 1 < text.size() && (text[i + 1] == '[' || text[i + 1] == '\\')) {
            pending += text[++i];
            continue;
        }
        const std::size_t end = text[i] == '[' ? text.find(']', i + 1) : std::string_view::npos;
        if (end != std::string_view::npos) {
            std::string tag(text.substr(i + 1, end - i - 1));
            std::ranges::transform(tag, tag.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
            if (apply(tag)) {
                i = end;
                continue;
            }
        }
        pending += text[i];
    }
    flush();
    if (out.empty()) out.emplace_back();
    return out;
}

// --- Breaking -----------------------------------------------------------------------------------------------

namespace {

class Breaker {
public:
    Breaker(float width, const MeasureText& measure)
        : limit_(std::isfinite(width) ? std::max(0.0f, width) + 1 : kInfinite), measure_(measure) {}  // boxes round to whole pixels

    std::vector<std::vector<TextSpan>> lines{1};

    float width(const std::vector<TextSpan>& spans) const {
        float w = 0;
        for (const TextSpan& s : spans) w += measure_(s.text, s.style);
        return w;
    }
    bool fits(const std::vector<TextSpan>& line) const { return !(width(line) > limit_); }

    // Words (which may span styles), single spaces and line breaks in order.
    void wrap(const std::vector<TextSpan>& text, bool keep_spaces) {
        std::vector<TextSpan> word;
        for (const TextSpan& s : text) {
            std::size_t start = 0;
            for (std::size_t i = 0; i < s.text.size(); i++) {
                const char c = s.text[i];
                if (c != ' ' && c != '\n') continue;
                if (i > start) word.push_back({s.style, s.text.substr(start, i - start)});
                put(std::exchange(word, {}));
                if (c == '\n') end_line();
                else if (!lines.back().empty() || keep_spaces) spaces_.push_back({s.style, " "});
                start = i + 1;
            }
            if (start < s.text.size()) word.push_back({s.style, s.text.substr(start)});
        }
        put(std::move(word));
        keep_lone_spaces();
    }

    // The last line, shortened by clusters until "..." fits behind it.
    void ellipsize() {
        std::vector<TextSpan>& line = lines.back();
        TextStyle style = line.empty() ? TextStyle{} : line.back().style;
        while (!line.empty() && is_blank(line.back().text)) line.pop_back();
        if (!line.empty()) style = line.back().style;
        while (true) {
            line.push_back({style, "..."});
            if (line.size() == 1 || fits(line)) return;
            line.pop_back();
            TextSpan& last = line.back();
            std::u16string text = utf16(last.text);
            text.resize(previous_cluster(text, text.size()));
            while (!text.empty() && is_space(text.back())) text.pop_back();
            if (text.empty()) {
                line.pop_back();
            } else {
                last.text = utf8(text);
                style = last.style;
            }
        }
    }

private:
    const float limit_;
    const MeasureText& measure_;
    std::vector<TextSpan> spaces_;  // since the last word; dropped if the line wraps there
    float used_ = 0;

    void keep_lone_spaces() {
        if (lines.back().empty()) lines.back() = std::exchange(spaces_, {});
        spaces_.clear();
    }
    void end_line() {
        keep_lone_spaces();
        new_line();
    }
    void new_line() {
        lines.emplace_back();
        used_ = 0;
    }

    void put(std::vector<TextSpan> word) {
        if (word.empty()) return;
        const float word_width = width(word);
        float space_width = width(spaces_);
        if (!lines.back().empty() && used_ + space_width + word_width > limit_) {
            new_line();
            spaces_.clear();
            space_width = 0;
        }
        std::ranges::move(spaces_, std::back_inserter(lines.back()));
        spaces_.clear();
        used_ += space_width;
        if (used_ + word_width > limit_) return split(word);
        std::ranges::move(word, std::back_inserter(lines.back()));
        used_ += word_width;
    }

    // A word wider than a line continues the current one and breaks between clusters, at least one to a line.
    void split(const std::vector<TextSpan>& word) {
        used_ = width(lines.back());
        bool started = false;
        for (const TextSpan& s : word) {
            const std::u16string text = utf16(s.text);
            std::size_t from = 0;
            const auto take = [&](std::size_t to) {
                if (to > from) lines.back().push_back({s.style, utf8(std::u16string_view(text).substr(from, to - from))});
                from = to;
            };
            for (std::size_t at = 0; at < text.size();) {
                const std::size_t next = next_cluster(text, at);
                const float w = measure_(utf8(std::u16string_view(text).substr(at, next - at)), s.style);
                if (used_ + w > limit_ && started) {
                    take(at);
                    new_line();
                }
                used_ += w;
                started = true;
                at = next;
            }
            take(text.size());
        }
    }
};

// Collapsed (or with tabs as four spaces) and without carriage returns.
std::vector<TextSpan> normalized(std::vector<TextSpan> text, bool collapse) {
    bool after_space = true;  // drops leading white space
    for (TextSpan& s : text) {
        std::string out;
        for (const char c : s.text) {
            const bool space = c == ' ' || c == '\t' || c == '\n';
            if (c == '\r' || (collapse && space && after_space)) continue;
            if (collapse && space) out += ' ';
            else if (c == '\t') out += "    ";
            else out += c;
            after_space = space;
        }
        s.text = std::move(out);
    }
    return text;
}

// Neighbours of one style become one run.
TextRow to_line(std::vector<TextSpan> spans, const MeasureText& measure) {
    TextRow line;
    for (TextSpan& s : spans) {
        if (!line.runs.empty() && line.runs.back().style == s.style) line.runs.back().text += s.text;
        else line.runs.push_back({std::move(s), 0, 0});
    }
    for (TextRun& r : line.runs) {
        r.x = line.width;
        r.width = measure(r.text, r.style);
        line.width += r.width;
    }
    return line;
}

}  // namespace

TextRows break_lines(const std::vector<TextSpan>& text, WhiteSpace white_space, float width, int max_lines, bool ellipsis, const MeasureText& measure) {
    Breaker b(width, measure);
    if (white_space != WhiteSpace::kNoWrap) b.wrap(normalized(text, white_space == WhiteSpace::kNormal), white_space == WhiteSpace::kPreWrap);
    else std::ranges::copy_if(text, std::back_inserter(b.lines.back()), [](const TextSpan& s) { return !s.text.empty(); });
    const bool cut = max_lines > 0 && b.lines.size() > static_cast<std::size_t>(max_lines);
    if (cut) b.lines.resize(static_cast<std::size_t>(max_lines));
    if (ellipsis && (cut || !b.fits(b.lines.back()))) b.ellipsize();
    TextRows out;
    for (std::vector<TextSpan>& line : b.lines) {
        out.lines.push_back(to_line(std::move(line), measure));
        out.width = std::max(out.width, out.lines.back().width);
    }
    return out;
}

// --- Elements -----------------------------------------------------------------------------------------------

namespace {

constexpr float kLabelSize = 20, kFieldSize = 18, kFieldPadX = 10, kFieldPadY = 6;

bool off_grid(const Element& e) {
    const std::string_view declared = e.owner.root().computed.keyword("-sb-pixel-grid", {});
    return declared.empty() ? e.owner.context().pixel_grid == 0 : declared == "none";
}

SkFontMetrics metrics(const SkFont& font) {
    SkFontMetrics m;
    font.getMetrics(&m);
    return m;
}
// Whole pixels, unless the document lays out off the grid: there baselines sit where the font's real height puts them.
float line_height(const Element& e, const SkFont& font) {
    const SkFontMetrics m = metrics(font);
    const float h = m.fDescent - m.fAscent;
    return off_grid(e) ? h : std::ceil(h);
}

float constrain(float v, float limit, MeasureMode mode) {
    return mode == MeasureMode::kExactly ? limit : mode == MeasureMode::kAtMost ? std::min(v, limit) : v;
}

}  // namespace

std::optional<SkFont> Texts::font(const Element& e, float scale) const {
    const Value* reference = e.computed.get("font");
    const std::string* named = reference == nullptr ? nullptr : reference->string();
    sk_sp<SkTypeface> own = named == nullptr || named->empty() || *named == "none" ? nullptr : assets_.typeface(e.component_id, *named);
    if (!own && !face_) return std::nullopt;
    const float fallback = e.is("TextField") ? kFieldSize : kLabelSize;
    const Length size = e.computed.length("font-size");
    const float px = std::max(1.0f, (size.is_fixed() ? size.px(scale, 0) : fallback * scale) * text_scale);
    const bool outline = own != nullptr;
    SkFont font(outline ? std::move(own) : face_, e.owner.exact_fonts() ? px : round_half_up(px * 2) / 2);
    if (outline) {  // outline text, not the pixel face: fractional positions and light hinting keep small sizes crisp
        font.setSubpixel(true);
        font.setHinting(SkFontHinting::kSlight);
    }
    return font;
}

std::optional<SkFont> Texts::house_font(float px) const {
    if (!face_) return std::nullopt;
    return SkFont(face_, round_half_up(std::max(1.0f, px) * 2) / 2);
}

SkFont Texts::styled(SkFont font, const TextStyle& style) {
    font.setEmbolden(style.bold);
    if (style.italic) font.setSkewX(-0.2f);
    return font;
}

float Texts::line_pitch(const Element& label, const SkFont& font, float scale) {
    const Length own = label.computed.length("line-height");
    return own.is_fixed() ? own.px(scale, 0) : line_height(label, font);
}

TextLine Texts::text_line(const Element& e, float scale) const {
    if (const auto f = font(e, scale)) {
        return {[f](std::u16string_view text) { return text_width(*f, utf8(text)); }, line_height(e, *f), -metrics(*f).fAscent};
    }
    const float px = e.computed.length("font-size").px(scale, kFieldSize * scale) * text_scale, cell = px * 0.5f;
    return {[cell](std::u16string_view text) { return static_cast<float>(count_clusters(text)) * cell; }, px * 1.25f, px};
}

bool Texts::breaks_lines(const Element& label) {
    const ComputedStyle& s = label.computed;
    return label.is("Label") && (label.flag("rich") || s.keyword("white-space", "nowrap") != "nowrap" || s.is("text-overflow", "ellipsis") || s.number("-sb-max-lines", 0) > 0);
}

const TextRows& Texts::lines(const Element& label, float width, float scale) {
    const auto f = font(label, scale);
    const std::string_view white_space = label.computed.keyword("white-space", "nowrap");
    Key key{shown(label, "text"), label.flag("rich"), label.computed.is("text-overflow", "ellipsis"),
            white_space == "normal" ? WhiteSpace::kNormal : white_space == "pre-wrap" ? WhiteSpace::kPreWrap : WhiteSpace::kNoWrap,
            static_cast<int>(std::max(0.0, label.computed.number("-sb-max-lines", 0))), f ? f->getTypeface()->uniqueID() : 0, f ? f->getSize() : 0,
            std::isfinite(width) ? round_half_up(width * 100) / 100 : width};
    Broken& b = broken_[label];
    if (b.key == key) return b.lines;
    b.lines = {};
    if (f) {
        b.lines = break_lines(key.rich ? parse_markup(key.text) : std::vector<TextSpan>{{{}, key.text}}, key.white_space, key.width, key.max_lines, key.ellipsis,
                              [&](std::string_view text, const TextStyle& style) { return text_width(styled(*f, style), text); });
    }
    b.key = std::move(key);
    return b.lines;
}

Size Texts::measure(const Element& e, float width, MeasureMode width_mode, float height, MeasureMode height_mode, float scale) {
    float w = 0, h = 0;
    if (e.is("Image")) {
        const std::string* source = e.prop("source").string();
        if (const Picture* p = source == nullptr ? nullptr : assets_.picture(e.component_id, *source)) {
            w = static_cast<float>(p->still().layout_width() * static_cast<double>(scale));
            h = static_cast<float>(p->still().layout_height() * static_cast<double>(scale));
        }
    } else if (const auto f = e.is("Label") || e.is("TextField") ? font(e, scale) : std::nullopt) {
        if (e.is("TextField")) {
            const std::string value(e.text("text")), text = value.empty() ? shown(e, "placeholder") : value;
            float lines = 0;
            for (const auto line : std::views::split(std::string_view(text), '\n')) {
                w = std::max(w, text_width(*f, std::string_view(line)));
                lines++;
            }
            w += 2 * kFieldPadX * scale;
            h = line_height(e, *f) * std::max(1.0f, lines) + 2 * kFieldPadY * scale;
        } else if (breaks_lines(e)) {
            const TextRows& broken = lines(e, width_mode == MeasureMode::kUndefined ? kInfinite : width, scale);
            w = std::ceil(broken.width);
            h = line_pitch(e, *f, scale) * static_cast<float>(std::max<std::size_t>(1, broken.lines.size()));
        } else {
            w = text_width(*f, shown(e, "text"));
            h = line_pitch(e, *f, scale);
        }
    }
    return {constrain(w, width, width_mode), constrain(h, height, height_mode)};
}

float Texts::baseline(const Element& e, float width, float height, float scale) {
    const bool field = e.is("TextField");
    const auto f = field || e.is("Label") ? font(e, scale) : std::nullopt;
    if (!f) return height;
    const SkFontMetrics m = metrics(*f);
    const float line = m.fDescent - m.fAscent;
    if (field && e.flag("multiline")) return kFieldPadY * scale - m.fAscent;
    const Length own = field ? Length{} : e.computed.length("-sb-baseline");
    if (own.kind == Length::Kind::kPercent) return height * own.value / 100;
    if (own.is_fixed()) return own.px(scale, 0);
    if (!field && breaks_lines(e)) {
        const auto count = static_cast<float>(std::max<std::size_t>(1, lines(e, width, scale).lines.size()));
        const float pitch = line_pitch(e, *f, scale);
        const float lead = e.computed.length("line-height").is_fixed() ? (pitch - line) / 2 : 0;  // each line centred in its box
        return (height - pitch * count) / 2 + lead - m.fAscent;
    }
    return (height - line) / 2 - m.fAscent;
}

}  // namespace mason::ui
