#include "json.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>

namespace mason::ui::author {

namespace {

constexpr std::size_t kMaxStringUnits = 1 << 20, kMaxKeyUnits = 50'000;
constexpr std::ptrdiff_t kMaxDigits = 64;

// The length of the UTF-8 sequence at `i`, 0 when it is not one: overlong forms, surrogates and what lies beyond
// U+10FFFF are none.
std::size_t sequence(std::string_view s, std::size_t i) {
    const auto at = [&](std::size_t k) { return k < s.size() ? static_cast<unsigned char>(s[k]) : 0U; };
    const auto tail = [&](std::size_t k) { return (at(k) & 0xC0U) == 0x80U; };
    const unsigned c = at(i);
    if (c < 0x80) return 1;
    if (c >= 0xC2 && c <= 0xDF) return tail(i + 1) ? 2 : 0;
    if (c >= 0xE0 && c <= 0xEF) {
        const unsigned n = at(i + 1);
        return tail(i + 1) && tail(i + 2) && !(c == 0xE0 && n < 0xA0) && !(c == 0xED && n >= 0xA0) ? 3 : 0;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        const unsigned n = at(i + 1);
        return tail(i + 1) && tail(i + 2) && tail(i + 3) && !(c == 0xF0 && n < 0x90) && !(c == 0xF4 && n >= 0x90) ? 4 : 0;
    }
    return 0;
}

struct Refused {
    std::string_view code;
    std::string message;
};

class Parser {
public:
    explicit Parser(std::string_view text) : s_(text) {}

    Value document() {
        space();
        if (i_ == s_.size()) fail("Empty JSON document");
        Value v = value(0);
        space();
        if (i_ != s_.size()) fail("Trailing content after the JSON value");
        return v;
    }

private:
    [[noreturn]] void refuse(std::string_view code, const std::string& message) const { throw Refused{code, message}; }
    [[noreturn]] void fail(const std::string& message) const {
        refuse("MALFORMED_JSON", message + " at line " + std::to_string(1 + std::ranges::count(s_.substr(0, i_), '\n')));
    }
    char peek() const { return i_ < s_.size() ? s_[i_] : '\0'; }
    void space() { while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) i_++; }

    Value value(int depth) {
        switch (peek()) {
            case '{': return object(depth + 1);
            case '[': return array(depth + 1);
            case '"': return string(kMaxStringUnits);
            case 't': return literal("true"), Value(true);
            case 'f': return literal("false"), Value(false);
            case 'n': return literal("null"), Value();
            default: return number();
        }
    }

    void literal(std::string_view w) {
        if (s_.substr(i_, w.size()) != w) fail("Unrecognized token");
        i_ += w.size();
        const char next = peek();
        if ((next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') || (next >= '0' && next <= '9') || next == '_') fail("Unrecognized token");
    }

    Value object(int depth) {
        if (depth > kJsonDepth) refuse("LIMIT_EXCEEDED", "Nested deeper than " + std::to_string(kJsonDepth));
        i_++;
        Object fields;
        space();
        if (peek() == '}') return i_++, Value(std::move(fields));
        while (true) {
            space();
            if (peek() != '"') fail("Expected a field name");
            std::string key = string(kMaxKeyUnits);
            space();
            if (peek() != ':') fail("Expected ':' after a field name");
            i_++;
            space();
            // Sorted as they come; most files are.
            const auto place = fields.empty() || fields.back().first < key ? fields.end() : std::ranges::lower_bound(fields, key, {}, &Field::first);
            if (place != fields.end() && place->first == key) {
                refuse("DUPLICATE_KEY", "Duplicate field '" + key + "' at line " + std::to_string(1 + std::ranges::count(s_.substr(0, i_), '\n')));
            }
            const auto index = place - fields.begin();
            Value v = value(depth);
            fields.emplace(fields.begin() + index, std::move(key), std::move(v));
            space();
            const char c = peek();
            if (c != ',' && c != '}') fail("Expected ',' or '}' in an object");
            i_++;
            if (c == '}') return fields;
        }
    }

    Value array(int depth) {
        if (depth > kJsonDepth) refuse("LIMIT_EXCEEDED", "Nested deeper than " + std::to_string(kJsonDepth));
        i_++;
        Array items;
        space();
        if (peek() == ']') return i_++, Value(std::move(items));
        while (true) {
            space();
            items.push_back(value(depth));
            space();
            const char c = peek();
            if (c != ',' && c != ']') fail("Expected ',' or ']' in an array");
            i_++;
            if (c == ']') return items;
        }
    }

    Value number() {
        const std::size_t from = i_;
        const auto digits = [&] {
            const std::size_t first = i_;
            while (peek() >= '0' && peek() <= '9') i_++;
            return i_ - first;
        };
        if (peek() == '-') i_++;
        const bool zero = peek() == '0';
        const std::size_t whole = digits();
        if (whole == 0) fail("Unexpected character");
        if (zero && whole > 1) fail("Leading zeroes are not allowed");
        bool integer = true;
        if (peek() == '.') {
            integer = false;
            i_++;
            if (digits() == 0) fail("A decimal point needs digits after it");
        }
        if (peek() == 'e' || peek() == 'E') {
            integer = false;
            i_++;
            if (peek() == '+' || peek() == '-') i_++;
            if (digits() == 0) fail("An exponent needs digits");
        }
        const std::string_view text = s_.substr(from, i_ - from);
        if (std::ranges::count_if(text, [](char c) { return c >= '0' && c <= '9'; }) > kMaxDigits) refuse("LIMIT_EXCEEDED", "Number has more than " + std::to_string(kMaxDigits) + " digits");
        const char next = peek();
        if ((next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') || next == '_' || next == '.' || next == '+' || next == '-') fail("Unexpected character after a number");
        if (integer) {
            int64_t n = 0;
            const auto r = std::from_chars(text.data(), text.data() + text.size(), n);
            constexpr int64_t kMax = int64_t{1} << 53;
            if (r.ec != std::errc() || n > kMax || n < -kMax) refuse("NUMBER_PRECISION", "Integer " + std::string(text) + " is outside +/-2^53");
            return static_cast<double>(n);
        }
        double n = 0;
        const auto r = std::from_chars(text.data(), text.data() + text.size(), n);
        // Out of range is too large or too small to tell from 0; only the first cannot be held.
        if (r.ec == std::errc::result_out_of_range) {
            if (!underflows(text)) refuse("NUMBER_PRECISION", "Number " + std::string(text) + " overflows binary64");
            n = 0;
        }
        return n;
    }

    // Whether a number out of range is one that is too small.
    static bool underflows(std::string_view text) {
        const std::size_t e = text.find_first_of("eE");
        const std::string_view mantissa = text.substr(0, e);
        long long exponent = 0;
        if (e != std::string_view::npos) {
            const std::size_t from = e + (text[e + 1] == '+' ? 2 : 1);
            if (std::from_chars(text.data() + from, text.data() + text.size(), exponent).ec != std::errc()) return text[e + 1] == '-';
        }
        // The power of ten of the first digit that counts.
        const std::size_t point = std::min(mantissa.find('.'), mantissa.size());
        const std::size_t first = mantissa.find_first_of("123456789");
        if (first == std::string_view::npos) return true;
        const long long place = first < point ? static_cast<long long>(point - first) - 1 : -static_cast<long long>(first - point);
        return place + exponent < 0;
    }

    unsigned hex4() {
        unsigned v = 0;
        for (int k = 0; k < 4; k++) {
            const char c = peek();
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0) fail("Expected four hex digits after \\u");
            v = v * 16 + static_cast<unsigned>(d);
            i_++;
        }
        return v;
    }

    [[noreturn]] void unpaired(unsigned u) const {
        char hex[8] = {};
        std::to_chars(hex, hex + sizeof hex, u, 16);
        std::string upper(hex);
        for (char& c : upper) if (c >= 'a') c = static_cast<char>(c - 'a' + 'A');
        refuse("INVALID_TEXT", "Unpaired surrogate U+" + upper + " in string");
    }

    static void append(std::string& out, unsigned c) {
        const auto put = [&](unsigned b) { out += static_cast<char>(static_cast<unsigned char>(b)); };
        if (c < 0x80) return put(c);
        if (c < 0x800) return put(0xC0U | c >> 6U), put(0x80U | (c & 0x3FU));
        if (c < 0x10000) return put(0xE0U | c >> 12U), put(0x80U | (c >> 6U & 0x3FU)), put(0x80U | (c & 0x3FU));
        put(0xF0U | c >> 18U), put(0x80U | (c >> 12U & 0x3FU)), put(0x80U | (c >> 6U & 0x3FU)), put(0x80U | (c & 0x3FU));
    }

    std::string string(std::size_t limit) {
        i_++;
        std::string out;
        std::size_t units = 0;
        while (true) {
            if (i_ == s_.size()) fail("Unexpected end of input in a string");
            const auto c = static_cast<unsigned char>(s_[i_]);
            if (c == '"') break;
            if (c < 0x20) fail("Unescaped control character in a string");
            if (++units > limit) refuse("LIMIT_EXCEEDED", "String is longer than " + std::to_string(limit) + " characters");
            if (c != '\\') {
                const std::size_t n = sequence(s_, i_);
                if (n == 4) units++;
                out.append(s_, i_, n);
                i_ += n;
                continue;
            }
            i_++;
            const char e = peek();
            i_++;
            switch (e) {
                case '"': case '\\': case '/': out += e; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned u = hex4();
                    if (u >= 0xDC00 && u <= 0xDFFF) unpaired(u);
                    if (u >= 0xD800 && u <= 0xDBFF) {
                        if (s_.substr(i_, 2) != "\\u") unpaired(u);
                        i_ += 2;
                        const unsigned low = hex4();
                        if (low < 0xDC00 || low > 0xDFFF) unpaired(u);
                        u = 0x10000 + ((u - 0xD800) << 10U) + (low - 0xDC00);
                        units++;
                    }
                    append(out, u);
                    break;
                }
                default: i_--; fail("Unrecognized character escape");
            }
        }
        i_++;
        return out;
    }

    std::string_view s_;
    std::size_t i_ = 0;
};

void write_string(std::string& out, std::string_view s) {
    out += '"';
    for (const char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    out += "\\u00";
                    out += "01"[c >> 4];
                    out += "0123456789abcdef"[c & 15];
                } else {
                    out += c;
                }
        }
    }
    out += '"';
}

void write_value(std::string& out, const Value& v, std::size_t depth) {
    const auto lines = [&](const auto& items, char open, char close, auto&& item) {
        out += open;
        bool first = true;
        for (const auto& i : items) {
            out += first ? "\n" : ",\n";
            first = false;
            out.append(2 * (depth + 1), ' ');
            item(i);
        }
        if (!first) out.append("\n").append(2 * depth, ' ');
        out += close;
    };
    if (v.is_null()) out += "null";
    else if (const bool* b = v.boolean()) out += *b ? "true" : "false";
    else if (const double* n = v.number()) out += number_text(*n);
    else if (const std::string* s = v.string()) write_string(out, *s);
    else if (const Array* a = v.array()) lines(*a, '[', ']', [&](const Value& i) { write_value(out, i, depth + 1); });
    else lines(*v.object(), '{', '}', [&](const Field& f) {
        write_string(out, f.first);
        out += ": ";
        write_value(out, f.second, depth + 1);
    });
}

}  // namespace

bool is_utf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const std::size_t n = sequence(s, i);
        if (n == 0) return false;
        i += n;
    }
    return true;
}

std::optional<Value> parse_json(std::string_view text, std::string_view entry, Findings& d) {
    if (text.starts_with("\xEF\xBB\xBF")) return d.error("INVALID_TEXT", entry, "", "UTF-8 byte-order mark is not allowed"), std::nullopt;
    if (!is_utf8(text)) return d.error("INVALID_TEXT", entry, "", "Not valid UTF-8"), std::nullopt;
    try {
        return Parser(text).document();
    } catch (const Refused& r) {
        d.error(r.code, entry, "", r.message);
        return std::nullopt;
    }
}

std::string write_json(const Value& v) {
    std::string out;
    write_value(out, v, 0);
    return out + "\n";
}

}  // namespace mason::ui::author
