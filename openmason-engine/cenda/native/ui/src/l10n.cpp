#include "l10n.hpp"

#include "text_edit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace mason::ui {

namespace {

// --- Characters ------------------------------------------------------------------------------------------------

struct CodePoint {
    char32_t value;
    std::size_t size;
};

CodePoint code_point(std::string_view s, std::size_t at) {
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(s[at + i]); };
    const unsigned char lead = byte(0);
    if (lead < 0x80) return {lead, 1};
    const std::size_t size = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
    if (lead < 0xC0 || at + size > s.size()) return {0xFFFD, 1};
    char32_t value = lead & (0x7Fu >> size);
    for (std::size_t i = 1; i < size; i++) value = value << 6 | (byte(i) & 0x3Fu);
    return {value, size};
}

void append(std::string& out, char16_t c) { out += utf8({&c, 1}); }

// As Java's Character.isWhitespace: no-break spaces are none.
bool is_space(char32_t c) {
    return (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x20) || c == 0x1680 || (c >= 0x2000 && c <= 0x200A && c != 0x2007)
        || c == 0x2028 || c == 0x2029 || c == 0x205F || c == 0x3000;
}

// The value of a decimal digit of any script, or -1.
int digit(char32_t c) {
    static constexpr char32_t kZeros[] = {0x0030, 0x0660, 0x06F0, 0x07C0, 0x0966, 0x09E6, 0x0A66, 0x0AE6, 0x0B66, 0x0BE6,
        0x0C66, 0x0CE6, 0x0D66, 0x0DE6, 0x0E50, 0x0ED0, 0x0F20, 0x1040, 0x1090, 0x17E0, 0x1810, 0x1946, 0x19D0, 0x1A80, 0x1A90,
        0x1B50, 0x1BB0, 0x1C40, 0x1C50, 0xA620, 0xA8D0, 0xA900, 0xA9D0, 0xA9F0, 0xAA50, 0xABF0, 0xFF10};
    for (const char32_t zero : kZeros) if (c >= zero && c < zero + 10) return static_cast<int>(c - zero);
    return -1;
}

// `word` in a space-separated list.
bool listed(std::string_view list, std::string_view word) {
    if (word.empty()) return false;
    for (std::size_t at = list.find(word); at != std::string_view::npos; at = list.find(word, at + 1)) {
        const std::size_t end = at + word.size();
        if ((at == 0 || list[at - 1] == ' ') && (end == list.size() || list[end] == ' ')) return true;
    }
    return false;
}

// --- Decimals ------------------------------------------------------------------------------------------------

// An exact decimal. It keeps its trailing zeros: "1.0" is plural in English, "1" is not.
struct Decimal {
    bool negative = false;
    std::string whole, fraction;  // digits; no leading zeros in `whole`

    void normalize() {
        whole.erase(0, std::min(whole.find_first_not_of('0'), whole.size()));
        if (whole.empty() && fraction.find_first_not_of('0') == std::string::npos) negative = false;
    }
    std::string text() const {
        return (negative ? "-" : "") + (whole.empty() ? "0" : whole) + (fraction.empty() ? "" : "." + fraction);
    }
    bool equals(const Decimal& o) const {
        const std::size_t n = std::max(fraction.size(), o.fraction.size());
        return negative == o.negative && whole == o.whole && padded(n) == o.padded(n);
    }
    // The fraction, filled with zeros to `n` digits.
    std::string padded(std::size_t n) const { return fraction + std::string(n - fraction.size(), '0'); }
};

// What `new BigDecimal(text)` accepts, up to exponents nobody writes: 1e999999999 would be a gigabyte of zeros.
std::optional<Decimal> parse_decimal(std::string_view s) {
    constexpr int kMaxExponent = 9999;
    Decimal d;
    std::size_t at = 0;
    const auto sign = [&] {
        if (at == s.size() || (s[at] != '-' && s[at] != '+')) return false;
        return s[at++] == '-';
    };
    const auto next_digit = [&] {
        if (at == s.size()) return -1;
        const CodePoint c = code_point(s, at);
        const int value = digit(c.value);
        if (value >= 0) at += c.size;
        return value;
    };
    d.negative = sign();
    std::string digits;
    std::optional<std::size_t> point;
    while (true) {
        if (const int v = next_digit(); v >= 0) {
            digits += static_cast<char>('0' + v);
        } else if (at < s.size() && s[at] == '.' && !point) {
            point = digits.size();
            at++;
        } else {
            break;
        }
    }
    if (digits.empty()) return std::nullopt;
    int exponent = 0;
    if (at < s.size() && (s[at] == 'e' || s[at] == 'E')) {
        at++;
        const bool down = sign();
        int v = next_digit();
        if (v < 0) return std::nullopt;
        for (; v >= 0; v = next_digit()) {
            exponent = exponent * 10 + v;
            if (exponent > kMaxExponent) return std::nullopt;
        }
        if (down) exponent = -exponent;
    }
    if (at != s.size()) return std::nullopt;
    const int shifted = static_cast<int>(point.value_or(digits.size())) + exponent;
    if (shifted < 0) digits.insert(0, static_cast<std::size_t>(-shifted), '0');
    const auto split = static_cast<std::size_t>(std::max(shifted, 0));
    if (split > digits.size()) digits.append(split - digits.size(), '0');
    d.whole = digits.substr(0, split);
    d.fraction = digits.substr(split);
    d.normalize();
    return d;
}

Decimal subtract(const Decimal& a, const Decimal& b) {
    const std::size_t scale = std::max(a.fraction.size(), b.fraction.size()), size = std::max(a.whole.size(), b.whole.size()) + 1;
    const auto digits = [&](const Decimal& d) { return std::string(size - d.whole.size(), '0') + d.whole + d.padded(scale); };
    std::string x = digits(a), y = digits(b);
    Decimal out;
    const bool add = a.negative != b.negative, swap = !add && x < y;
    if (swap) std::swap(x, y);
    int carry = 0;
    for (std::size_t i = x.size(); i-- > 0;) {
        const int v = x[i] - '0' + carry + (add ? y[i] - '0' : '0' - y[i]);
        carry = v < 0 ? -1 : v / 10;
        x[i] = static_cast<char>('0' + (v + 10) % 10);
    }
    out.negative = a.negative != swap;
    out.whole = x.substr(0, size);
    out.fraction = x.substr(size);
    out.normalize();
    return out;
}

// --- Locales -------------------------------------------------------------------------------------------------

struct Locale {
    std::string language, region, variant;
};

Locale parse_locale(std::string_view tag) {
    const auto all = [](std::string_view s, char from, char to) { return std::ranges::all_of(s, [=](char c) { return (c | 0x20) >= from && (c | 0x20) <= to; }); };
    Locale out;
    for (std::size_t at = 0; at <= tag.size();) {
        const std::size_t end = std::min(tag.find('-', at), tag.size());
        const std::string_view part = tag.substr(at, end - at);
        if (at == 0) {
            if (part != "und") out.language = part;
        } else if (part.size() <= 1) {
            break;  // an extension
        } else if (out.region.empty() && out.variant.empty() && (part.size() == 2 || (part.size() == 3 && all(part, '0', '9')))) {
            out.region = part;
        } else if (part.size() != 4 || !all(part, 'a', 'z')) {  // else a script
            out.variant += (out.variant.empty() ? "" : "-") + std::string(part);
        }
        at = end + 1;
    }
    return out;
}

// Where a locale's messages are looked for, best first. A catalog for a script ("zh-Hant") is never among them.
void add_chain(const Locale& l, std::vector<std::string>& out) {
    const std::string language = l.language.empty() ? "und" : l.language, region = l.region.empty() ? "" : "-" + l.region;
    if (!l.variant.empty()) out.push_back(language + region + "-" + l.variant);
    if (!l.region.empty()) out.push_back(language + region);
    out.push_back(language);
}

// Number formats as java.text.NumberFormat has them (CLDR, JDK 25). A region that differs from its language is listed
// itself; what is not listed at all has the first, neutral format.
struct NumberFormat {
    const char *group, *decimal, *minus, *before_percent, *after_percent;
    char16_t zero;
    std::string_view locales;
};
constexpr NumberFormat kNumberFormats[] = {
    {",", ".", "-", "", "%", 0x0030,
        "es-419 es-BR es-BZ es-CU es-DO es-GT es-HN es-JP es-MX es-NI es-PA es-PE es-PR es-SV es-US"},
    {"\u00a0", ",", "-", "", "%", 0x0030,
        "af agq bg dyo en-CZ en-HU en-PT en-SK en-ZA eo es-CR ewo ff hu hy ie ka kab kea kk ksf ky lv nmg os pl "
        "pt-AO pt-CH pt-CV pt-FR pt-GQ pt-GW pt-LU pt-MO pt-MZ pt-PT pt-ST pt-TL sah shi sq szl tg tzm uk uz yav"},
    {",", ".", "\u200e-", "", "\u200e%\u200e", 0x0030, "ar"},
    {"\u066c", "\u066b", "\u061c-", "", "\u066a\u061c", 0x0660,
        "ar-BH ar-DJ ar-EG ar-ER ar-IL ar-IQ ar-JO ar-KM ar-KW ar-LB ar-MR ar-OM ar-PS ar-QA ar-SA ar-SD ar-SO ar-SS "
        "ar-SY ar-TD ar-YE"},
    {".", ",", "\u200e-", "", "\u200e%\u200e", 0x0030, "ar-DZ ar-LY ar-MA ar-TN"},
    {",", ".", "-", "", "%", 0x09E6, "as bn mni"},
    {".", ",", "-", "", "%", 0x0030,
        "ast az bs el en-BE en-ES en-ID en-IT en-NL en-PL en-RO en-SI es-AR es-BO es-CL es-CO es-EC es-PY es-UY "
        "es-VE fur fy ia id in is it jgo jv kgp kkj lij ln lo lu mgh ms-BN ms-ID mua nl nnh pt rw sc seh sg sr su "
        "sw-CD vi vmw wo yrl"},
    {"\u00a0", ",", "-", "", "\u00a0%", 0x0030,
        "bas be br cs cv de-AT dua en-FI en-NO en-SE fr-CA ht ru sk smn tk tt zgh"},
    {",", ".", "-", "", "%", 0x0966, "bgc bho mr ne raj sa"},
    {".", ",", "-", "", "\u00a0%", 0x0030,
        "ca da de dsb en-AT en-DE en-DK es fr-LU fr-MA gl hsb kl lb mk nds qu-BO rn ro"},
    {",", ".", "-", "", "\u00a0%", 0x0030, "ce qu"},
    {"\u066c", "\u066b", "\u200f-", "", "\u00a0\u066a", 0x0660, "ckb"},
    {"\u2019", ".", "-", "", "%", 0x0030, "de-CH de-LI en-CH it-CH tn"},
    {"\u00a0", ".", "-", "", "%", 0x0030, "dje khq mfe nso ses twq xh"},
    {",", ".", "-", "", "%", 0x0F20, "dz"},
    {"\u202f", ",", "-", "", "%", 0x0030, "en-FR fr-CH vec"},
    {"\u00a0", ",", "\u2212", "", "%", 0x0030, "et"},
    {".", ",", "\u2212", "%\u00a0", "", 0x0030, "eu"},
    {"\u066c", "\u066b", "\u200e\u2212", "", "\u066a", 0x06F0, "fa"},
    {"\u00a0", ",", "\u2212", "", "\u00a0%", 0x0030, "fi ksh lt nb nn no se sv"},
    {".", ",", "\u2212", "", "\u00a0%", 0x0030, "fo hr sl"},
    {"\u202f", ",", "-", "", "\u00a0%", 0x0030, "fr"},
    {"\u2019", ".", "\u2212", "", "\u00a0%", 0x0030, "gsw rm"},
    {",", ".", "\u200e-", "", "%", 0x0030, "he iw ur"},
    {"\u066c", "\u066b", "\u200e-\u200e", "", "\u066a", 0x06F0, "ks lrc mzn ps"},
    {".", ",", "-", "%", "", 0x0030, "ku tr"},
    {"\u2019", ",", "-", "", "%", 0x0030, "lmo wae"},
    {",", ".", "-", "", "%", 0x1040, "my"},
    {"\u060c", ".", "-", "", "%", 0x07C0, "nqo"},
    {"\u00a0", ",", "-", "", "\u202f%", 0x0030, "oc"},
    {",", ".", "-", "", "%", 0x1C50, "sat"},
    {"\u066c", ".", "\u061c-", "", "\u066a\u061c", 0x0660, "sd"},
    {"\u066c", "\u066b", "\u200e-\u200e", "", "%", 0x06F0, "ur-IN"},
};

const NumberFormat& number_format(const Locale& l) {
    for (const std::string& name : {l.language + "-" + l.region, l.language}) {
        for (const NumberFormat& f : kNumberFormats) if (listed(f.locales, name)) return f;
    }
    return kNumberFormats[0];
}

enum class NumberStyle { kNone, kPlain, kInteger, kPercent };

std::string format(Decimal d, const NumberFormat& f, NumberStyle style) {
    if (style == NumberStyle::kPercent) {
        d.fraction += "00";
        d.whole += d.fraction.substr(0, 2);
        d.fraction.erase(0, 2);
    }
    // At most three decimals, or none; a tie goes to the even digit.
    std::string digits = d.whole + d.fraction;
    std::size_t decimals = d.fraction.size();
    const std::size_t most = style == NumberStyle::kPlain ? 3 : 0;
    if (decimals > most) {
        const std::string rest = digits.substr(digits.size() - (decimals - most));
        digits.resize(digits.size() - rest.size());
        decimals = most;
        const bool odd = !digits.empty() && (digits.back() - '0') % 2 != 0;
        if (rest[0] > '5' || (rest[0] == '5' && (odd || rest.find_first_not_of('0', 1) != std::string::npos))) {
            std::size_t i = digits.size();
            while (i > 0 && digits[i - 1] == '9') digits[--i] = '0';
            if (i == 0) digits.insert(0, 1, '1');
            else digits[i - 1]++;
        }
    }
    while (decimals > 0 && digits.back() == '0') {
        digits.pop_back();
        decimals--;
    }
    const std::size_t whole = digits.size() - decimals, zeros = std::min(digits.find_first_not_of('0'), whole);
    std::string out = std::string(d.negative ? f.minus : "") + (style == NumberStyle::kPercent ? f.before_percent : "");
    if (zeros == whole) append(out, f.zero);
    for (std::size_t i = zeros; i < digits.size(); i++) {
        if (i == whole) out += f.decimal;
        else if (i > zeros && i < whole && (whole - i) % 3 == 0) out += f.group;
        append(out, static_cast<char16_t>(f.zero + (digits[i] - '0')));
    }
    return out + (style == NumberStyle::kPercent ? f.after_percent : "");
}

// --- Plurals (CLDR 44 cardinals; UTS #35 names the operands) ------------------------------------------------------

std::string_view plural_category(const Locale& locale, const Decimal& n) {
    // The fraction's digits and the whole part; Java gives up on numbers from 2^62.
    const auto clamped = [](std::string_view digits) {
        int64_t value = 0;
        for (const char c : digits) {
            if (value > (int64_t{1} << 62) / 10) return std::numeric_limits<int64_t>::max();
            value = value * 10 + (c - '0');
        }
        return value < int64_t{1} << 62 ? value : std::numeric_limits<int64_t>::max();
    };
    const int64_t i = clamped(n.whole), f = clamped(n.fraction);
    const std::size_t v = n.fraction.size();
    const bool whole = n.fraction.find_first_not_of('0') == std::string::npos;
    const int64_t last_two = clamped(std::string_view(n.whole).substr(n.whole.size() - std::min<std::size_t>(n.whole.size(), 2)));
    const auto in = [](int64_t x, int64_t low, int64_t high) { return x >= low && x <= high; };
    const auto is = [&](int64_t k) { return whole && i == k; };                                             // n = k
    const auto n10 = [&](int64_t low, int64_t high) { return whole && in(last_two % 10, low, high); };    // n % 10 = low..high
    const auto n100 = [&](int64_t low, int64_t high) { return whole && in(last_two, low, high); };        // n % 100 = low..high

    const std::string_view l = locale.language;
    const bool portugal = l == "pt" && locale.region == "PT";
    if (portugal || listed("en de nl sv nb no nn fi et it ca gl", l)) return i == 1 && v == 0 ? "one" : "other";
    if (listed("es el hu tr bg ka kk", l)) return is(1) ? "one" : "other";
    if (l == "da") return is(1) || (!whole && i <= 1) ? "one" : "other";
    if (listed("pt fr", l)) return i <= 1 ? "one" : "other";
    if (l == "ro") return i == 1 && v == 0 ? "one" : v != 0 || is(0) || (!is(1) && n100(1, 19)) ? "few" : "other";
    if (listed("ru uk pl", l)) {
        if (v != 0) return "other";
        if (l == "pl" ? i == 1 : i % 10 == 1 && i % 100 != 11) return "one";
        return in(i % 10, 2, 4) && !in(i % 100, 12, 14) ? "few" : "many";
    }
    if (l == "be") {
        if (!whole) return "other";
        return n10(1, 1) && !n100(11, 11) ? "one" : n10(2, 4) && !n100(12, 14) ? "few" : "many";
    }
    if (listed("cs sk", l)) return v != 0 ? "many" : i == 1 ? "one" : in(i, 2, 4) ? "few" : "other";
    if (l == "ar") return is(0) ? "zero" : is(1) ? "one" : is(2) ? "two" : n100(3, 10) ? "few" : n100(11, 99) ? "many" : "other";
    if (listed("he iw", l)) return (i == 1 && v == 0) || (i == 0 && v != 0) ? "one" : i == 2 && v == 0 ? "two" : "other";
    if (l == "lt") {
        const bool teens = n100(11, 19);
        return n10(1, 1) && !teens ? "one" : n10(2, 9) && !teens ? "few" : f != 0 ? "many" : "other";
    }
    if (l == "lv") {
        if (n10(0, 0) || n100(11, 19) || (v == 2 && in(f % 100, 11, 19))) return "zero";
        return (n10(1, 1) && !n100(11, 11)) || (f % 10 == 1 && (v != 2 || f % 100 != 11)) ? "one" : "other";
    }
    return "other";
}

// --- Patterns ------------------------------------------------------------------------------------------------

struct Part;
struct Case {
    std::string keyword;  // empty: `exact` decides ("=1")
    Decimal exact;
    std::vector<Part> parts;
};

struct Part {
    enum class Kind { kText, kPound, kArgument, kPlural, kSelect } kind = Kind::kText;
    std::string text = {};  // or the argument's name
    NumberStyle style = NumberStyle::kNone;
    Decimal offset = {};
    std::vector<Case> cases = {};
};

class Parser {
public:
    explicit Parser(std::string_view pattern) : s_(pattern) {}

    std::vector<Part> pattern() { return message(false); }

private:
    // Positions are told in UTF-16 units, as Java counts them.
    [[noreturn]] void fail(const std::string& problem, std::size_t at) const {
        throw std::invalid_argument(problem + " (at " + std::to_string(utf16(s_.substr(0, at)).size()) + ")");
    }

    // To the end, or to the closing brace of a sub-message, which it leaves.
    std::vector<Part> message(bool nested) {
        if (++depth_ > kMaxDepth) fail("nested too deep", pos_);
        std::vector<Part> parts;
        std::string text;
        const auto flush = [&] {
            if (!text.empty()) parts.push_back({Part::Kind::kText, std::exchange(text, {})});
        };
        while (pos_ < s_.size() && s_[pos_] != '}') {
            const char c = s_[pos_];
            if (c == '\'') {
                quote(text);
            } else if (c == '{') {
                flush();
                parts.push_back(argument());
            } else if (c == '#' && plurals_ > 0) {
                flush();
                parts.push_back({Part::Kind::kPound});
                pos_++;
            } else {
                text += c;
                pos_++;
            }
        }
        if (nested && pos_ == s_.size()) fail("unterminated sub-message", pos_);
        if (!nested && pos_ < s_.size()) fail("unmatched '}'", pos_);
        flush();
        depth_--;
        return parts;
    }

    // Only an apostrophe before a special character quotes; '' is one apostrophe anywhere.
    void quote(std::string& text) {
        const std::size_t start = pos_++;
        const char next = peek();
        if (next == '\'') pos_++;
        if (next != '{' && next != '}' && next != '#') {
            text += '\'';
            return;
        }
        for (; pos_ < s_.size(); text += s_[pos_++]) {
            if (s_[pos_] != '\'') continue;
            pos_++;
            if (peek() != '\'') return;
        }
        fail("unterminated quote", start);
    }

    Part argument() {
        const std::size_t open = pos_++;
        skip_space();
        Part part{Part::Kind::kArgument, identifier("argument name")};
        skip_space();
        if (peek() == '}') {
            pos_++;
            return part;
        }
        expect(',');
        skip_space();
        const std::size_t type_at = pos_;
        const std::string type = identifier("argument type");
        skip_space();
        if (type == "number") part.style = number_style();
        else if (type == "plural") plural(part);
        else if (type == "select") select(part);
        else fail("unsupported argument type '" + type + "'", type_at);
        skip_space();
        if (peek() != '}') fail("expected '}' closing argument opened", open);
        pos_++;
        return part;
    }

    NumberStyle number_style() {
        if (peek() == '}') return NumberStyle::kPlain;
        expect(',');
        skip_space();
        const std::size_t at = pos_;
        const std::string style = identifier("number style");
        if (style == "integer") return NumberStyle::kInteger;
        if (style == "percent") return NumberStyle::kPercent;
        fail("unsupported number style '" + style + "'", at);
    }

    void plural(Part& part) {
        part.kind = Part::Kind::kPlural;
        expect(',');
        skip_space();
        if (constexpr std::string_view kOffset = "offset:"; s_.substr(pos_).starts_with(kOffset)) {
            pos_ += kOffset.size();
            skip_space();
            part.offset = number();
            skip_space();
        }
        plurals_++;
        cases(part, "plural", [&](std::size_t at) {
            Case c;
            if (peek() == '=') {
                pos_++;
                c.exact = number();
                if (std::ranges::any_of(part.cases, [&](const Case& o) { return o.keyword.empty() && o.exact.equals(c.exact); })) {
                    fail("duplicate selector =" + c.exact.text(), at);
                }
            } else {
                c.keyword = identifier("plural selector");
                if (!listed("zero one two few many other", c.keyword)) fail("unknown plural selector '" + c.keyword + "'", at);
            }
            return c;
        });
        plurals_--;
    }

    void select(Part& part) {
        part.kind = Part::Kind::kSelect;
        expect(',');
        skip_space();
        cases(part, "select", [&](std::size_t) { return Case{identifier("select case"), {}, {}}; });
    }

    template <typename Selector>
    void cases(Part& part, const std::string& type, Selector&& selector) {
        const auto has = [&](const std::string& keyword) { return std::ranges::find(part.cases, keyword, &Case::keyword) != part.cases.end(); };
        const std::size_t start = pos_;
        while (pos_ < s_.size() && peek() != '}') {
            const std::size_t at = pos_;
            Case c = selector(at);
            if (!c.keyword.empty() && has(c.keyword)) fail("duplicate selector " + c.keyword, at);
            skip_space();
            expect('{');
            c.parts = message(true);
            pos_++;
            part.cases.push_back(std::move(c));
            skip_space();
        }
        if (!has("other")) fail(type + " needs an 'other' case", start);
    }

    Decimal number() {
        const std::size_t start = pos_;
        if (peek() == '-') pos_++;
        while (pos_ < s_.size()) {
            const CodePoint c = code_point(s_, pos_);
            if (c.value != '.' && digit(c.value) < 0) break;
            pos_ += c.size;
        }
        const std::optional<Decimal> d = parse_decimal(s_.substr(start, pos_ - start));
        if (!d) fail("expected a number", start);
        return *d;
    }

    std::string identifier(const char* what) {
        const std::size_t start = pos_;
        while (pos_ < s_.size()) {
            const CodePoint c = code_point(s_, pos_);
            // Java looks at single UTF-16 units, so no letter beyond the basic plane counts.
            const bool letter = c.value < 0x10000 && is_letter_or_digit(c.value);
            if (!letter && c.value != '_' && c.value != '-' && c.value != '.') break;
            pos_ += c.size;
        }
        if (pos_ == start) fail(std::string("expected ") + what, start);
        return std::string(s_.substr(start, pos_ - start));
    }

    void expect(char c) {
        if (peek() != c) fail(std::string("expected '") + c + "'", pos_);
        pos_++;
    }

    char peek() const { return pos_ < s_.size() ? s_[pos_] : '\0'; }

    void skip_space() {
        while (pos_ < s_.size()) {
            const CodePoint c = code_point(s_, pos_);
            if (!is_space(c.value)) return;
            pos_ += c.size;
        }
    }

    static constexpr int kMaxDepth = 200;  // a pattern must not be able to overflow the stack
    const std::string_view s_;
    std::size_t pos_ = 0;
    int depth_ = 0;
    int plurals_ = 0;  // open plural cases: # is their number
};

std::string argument_text(const Value& v) {
    if (const double* n = v.number()) return is_integral(*n) ? std::to_string(static_cast<int64_t>(*n)) : java_text(*n);
    if (const bool* b = v.boolean()) return *b ? "true" : "false";
    return *v.string();
}

// Numbers, and strings that spell one.
std::optional<Decimal> argument_number(const Value& v) {
    if (v.boolean() != nullptr) return std::nullopt;
    const std::string text = argument_text(v);
    const auto blank = [](char c) { return static_cast<unsigned char>(c) <= ' '; };
    const auto first = std::ranges::find_if_not(text, blank);
    const auto last = std::find_if_not(text.rbegin(), std::make_reverse_iterator(first), blank).base();
    return parse_decimal(std::string_view(first, last));
}

struct Renderer {
    const Value& args;
    const Locale& locale;
    const NumberFormat& numbers;
    std::string out = {};

    // Null when missing; lists and objects are no arguments.
    const Value* argument(const std::string& name) const {
        const Value* v = args.field(name);
        return v == nullptr || v->is_null() || v->array() != nullptr || v->object() != nullptr ? nullptr : v;
    }

    void render(const std::vector<Part>& parts, const std::string& pound) {
        for (const Part& p : parts) {
            const Value* v = p.kind < Part::Kind::kArgument ? nullptr : argument(p.text);
            switch (p.kind) {
                case Part::Kind::kText: out += p.text; break;
                case Part::Kind::kPound: out += pound; break;
                case Part::Kind::kArgument: out += v == nullptr ? "{" + p.text + "}" : value(*v, p.style); break;
                case Part::Kind::kPlural: plural(p, v); break;
                case Part::Kind::kSelect: render(choose(p, v == nullptr ? "other" : argument_text(*v)), pound); break;
            }
        }
    }

    std::string value(const Value& v, NumberStyle style) const {
        if (style == NumberStyle::kNone && v.number() == nullptr) return argument_text(v);
        const std::optional<Decimal> d = argument_number(v);
        return d ? format(*d, numbers, style == NumberStyle::kNone ? NumberStyle::kPlain : style) : argument_text(v);
    }

    void plural(const Part& p, const Value* v) {
        const std::optional<Decimal> d = v == nullptr ? std::nullopt : argument_number(*v);
        if (!d) return render(choose(p, "other"), v == nullptr ? "{" + p.text + "}" : argument_text(*v));
        const Decimal shifted = subtract(*d, p.offset);
        const auto exact = std::ranges::find_if(p.cases, [&](const Case& c) { return c.keyword.empty() && c.exact.equals(*d); });
        render(exact != p.cases.end() ? exact->parts : choose(p, plural_category(locale, shifted)), format(shifted, numbers, NumberStyle::kPlain));
    }

    static const std::vector<Part>& choose(const Part& p, std::string_view keyword) {
        auto it = std::ranges::find(p.cases, keyword, &Case::keyword);
        if (it == p.cases.end() || keyword.empty()) it = std::ranges::find(p.cases, std::string_view("other"), &Case::keyword);
        return it->parts;
    }
};

// Deterministic: accented look-alikes for ASCII letters, brackets, and ~ up to 1.4 times the length.
std::string pseudo_localized(std::string_view text) {
    static constexpr std::u16string_view kLower = u"àƀçðéƒĝĥîĵķĺɱñöþǫŕšţûṽŵẋýž", kUpper = u"ÀƁÇÐÉƑĜĤÎĴĶĹṀÑÖÞǪŔŠŢÛṼŴẊÝŽ";
    static_assert(kLower.size() == 26 && kUpper.size() == 26);
    std::string out = "[";
    int length = 0;
    for (const char c : text) {
        if (c >= 'a' && c <= 'z') append(out, kLower[static_cast<std::size_t>(c - 'a')]);
        else if (c >= 'A' && c <= 'Z') append(out, kUpper[static_cast<std::size_t>(c - 'A')]);
        else out += c;
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) length++;
    }
    const int padding = static_cast<int>(std::ceil(length * 0.4)) - 2;  // the brackets are 2 already
    return out + std::string(static_cast<std::size_t>(std::max(padding, 0)), '~') + "]";
}

}  // namespace

// --- Catalogs ------------------------------------------------------------------------------------------------

struct Localizer::Catalog {
    Locale locale;
    const NumberFormat& numbers;
    std::map<std::string, std::vector<Part>, std::less<>> messages;
};

Localizer::Localizer(std::string fallback_locale) : fallback_(std::move(fallback_locale)) {
    set_locale(fallback_);
    revision_ = 0;
}

void Localizer::set_catalog(const std::string& locale, const std::map<std::string, std::string>& messages) {
    const Locale parsed = parse_locale(locale);
    Catalog catalog{parsed, number_format(parsed), {}};
    for (const auto& [key, pattern] : messages) {
        try {
            catalog.messages.emplace(key, Parser(pattern).pattern());
        } catch (const std::invalid_argument& e) {
            const std::string problem = e.what();
            // Java's exception adds the position again.
            throw std::invalid_argument("message '" + key + "' in " + locale + ": " + problem + problem.substr(problem.rfind(" (at ")));
        }
    }
    catalogs_[locale] = std::make_shared<const Catalog>(std::move(catalog));
    revision_++;
}

void Localizer::set_locale(const std::string& locale) {
    if (locale == locale_) return;
    locale_ = locale;
    chain_.clear();
    add_chain(parse_locale(locale_), chain_);
    add_chain(parse_locale(fallback_), chain_);
    revision_++;
}

void Localizer::set_pseudo(bool on) {
    if (pseudo_ != on) revision_++;
    pseudo_ = on;
}

const Localizer::Catalog* Localizer::catalog_for(std::string_view key) const {
    for (const std::string& locale : chain_) {
        const auto it = catalogs_.find(locale);
        if (it != catalogs_.end() && it->second->messages.contains(key)) return it->second.get();
    }
    return nullptr;
}

std::string Localizer::text(std::string_view key, const Value& args, std::string_view fallback) const {
    std::string out(fallback.empty() ? key : fallback);
    if (const Catalog* c = catalog_for(key)) {
        Renderer r{args, c->locale, c->numbers};
        r.render(c->messages.find(key)->second, {});
        out = std::move(r.out);
    }
    return pseudo_ ? pseudo_localized(out) : out;
}

}  // namespace mason::ui
