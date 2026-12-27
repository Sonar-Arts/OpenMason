#include "text_edit.hpp"

#include "text_tables.hpp"

#include <cmath>

namespace mason::ui {

// --- Encodings ----------------------------------------------------------------------------------------------------

namespace {

constexpr char32_t kReplacement = 0xFFFD;

bool is_high(char16_t c) { return (c & 0xFC00) == 0xD800; }
bool is_low(char16_t c) { return (c & 0xFC00) == 0xDC00; }
std::size_t units(char32_t c) { return c > 0xFFFF ? 2 : 1; }

// The code point at `i`; a lone surrogate is itself.
char32_t code_point(std::u16string_view s, std::size_t i) {
    if (!is_high(s[i]) || i + 1 == s.size() || !is_low(s[i + 1])) return s[i];
    return 0x10000 + ((static_cast<char32_t>(s[i]) - 0xD800) << 10) + (static_cast<char32_t>(s[i + 1]) - 0xDC00);
}

void append(std::u16string& out, char32_t c) {
    if (c > 0xFFFF) {
        out += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10));
        c = 0xDC00 + ((c - 0x10000) & 0x3FF);
    }
    out += static_cast<char16_t>(c);
}

}  // namespace

std::u16string utf16(std::string_view s) {
    std::u16string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const auto lead = static_cast<unsigned char>(s[i++]);
        const int more = lead < 0x80 ? 0 : lead >= 0xC2 && lead < 0xE0 ? 1 : (lead & 0xF0) == 0xE0 ? 2 : lead >= 0xF0 && lead < 0xF5 ? 3 : -1;
        char32_t c = more <= 0 ? lead : lead & (0x3Fu >> more);
        int read = 0;
        while (read < more && i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) {
            const auto next = static_cast<unsigned char>(s[i]);
            // No second byte makes an overlong form or passes U+10FFFF: such a lead stands alone, as in Java.
            if (read == 0 && ((lead == 0xE0 && next < 0xA0) || (lead == 0xF0 && next < 0x90) || (lead == 0xF4 && next > 0x8F))) break;
            c = (c << 6) | (next & 0x3Fu);
            i++;
            read++;
        }
        append(out, read != more || (c >= 0xD800 && c < 0xE000) ? kReplacement : c);
    }
    return out;
}

std::string utf8(std::u16string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        char32_t c = code_point(s, i);
        i += units(c);
        if (c >= 0xD800 && c < 0xE000) c = kReplacement;
        const int more = c < 0x80 ? 0 : c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
        constexpr unsigned kLead[] = {0x00, 0xC0, 0xE0, 0xF0};
        out += static_cast<char>(kLead[more] | (c >> (6 * more)));
        for (int k = more - 1; k >= 0; k--) out += static_cast<char>(0x80 | ((c >> (6 * k)) & 0x3F));
    }
    return out;
}

// --- Boundaries ------------------------------------------------------------------------------------------------------

namespace {

enum Cluster { kOther, kCr, kLf, kControl, kExtend, kZwj, kRegional, kPrepend, kSpacing, kL, kV, kT, kLv, kLvt, kPictographic };
enum Conjunct { kLinker = 1, kConsonant = 2, kConjunctExtend = 3 };
enum Direction { kStrongLeft = 1, kStrongRight = 2 };

struct Traits {
    int word, cluster, conjunct;
    bool letter_or_digit;
    int direction;
};

Traits traits(char32_t c) {
    const uint32_t* run = std::ranges::upper_bound(tables::kRuns, (static_cast<uint32_t>(c) << 8) | 0xFF) - 1;
    const unsigned t = tables::kTraits[*run & 0xFF];
    Traits out{static_cast<int>(t & 31), static_cast<int>(t >> 5 & 15), static_cast<int>(t >> 9 & 3), (t >> 11 & 1) != 0, static_cast<int>(t >> 12)};
    if (out.cluster == kLv && (c - 0xAC00) % 28 != 0) out.cluster = kLvt;
    return out;
}

// Whether two neighbours always stay together (UAX #29 GB3 to GB9b).
bool joined(int a, int b) {
    const auto control = [](int t) { return t == kCr || t == kLf || t == kControl; };
    if (control(a) || control(b)) return a == kCr && b == kLf;
    if (b == kExtend || b == kZwj || b == kSpacing || a == kPrepend) return true;
    return (a == kL && (b == kL || b == kV || b == kLv || b == kLvt)) || ((a == kLv || a == kV) && (b == kV || b == kT))
        || ((a == kLvt || a == kT) && b == kT);
}

// The end of "linker consonant" from `at` on, extends in between; 0 when that is not what follows (GB9c).
std::size_t conjunct_end(std::u16string_view s, std::size_t at) {
    for (bool linked = false; at < s.size();) {
        const char32_t c = code_point(s, at);
        at += units(c);
        const int t = traits(c).conjunct;
        if (t == kConsonant) return linked ? at : 0;
        if (t == 0) return 0;
        linked |= t == kLinker;
    }
    return 0;
}

// The end of the cluster that starts at `at`.
std::size_t cluster_end(std::u16string_view s, std::size_t at) {
    char32_t c = code_point(s, at);
    at += units(c);
    Traits last = traits(c);
    const bool pictographic = last.cluster == kPictographic;
    int regional = last.cluster == kRegional ? 1 : 0;
    while (at < s.size()) {
        if (last.conjunct == kConsonant) {
            if (const std::size_t end = conjunct_end(s, at)) {
                at = end;
                continue;
            }
        }
        c = code_point(s, at);
        const Traits next = traits(c);
        const bool emoji = pictographic && last.cluster == kZwj && next.cluster == kPictographic;
        const bool flag = regional % 2 == 1 && last.cluster == kRegional && next.cluster == kRegional;
        if (!emoji && !flag && !joined(last.cluster, next.cluster)) break;
        if (next.cluster == kRegional) regional++;
        last = next;
        at += units(c);
    }
    return at;
}

// The end of the segment (a word or something between words) that starts at `at`.
std::size_t segment_end(std::u16string_view s, std::size_t at) {
    std::size_t end = 0;
    for (int state = 1; at < s.size() && state != 0;) {
        const char32_t c = code_point(s, at);
        at += units(c);
        const int category = traits(c).word;
        if (category != tables::kWordCategories) state = tables::kWordStates[state * tables::kWordCategories + category];
        if (end == 0 || tables::kWordEnds[state] != 0) end = at;
    }
    return end;
}

using Next = std::size_t (*)(std::u16string_view, std::size_t);

// The last boundary at or before `i`.
std::size_t boundary_before(std::u16string_view s, std::size_t i, Next end_of) {
    std::size_t at = 0;
    while (at < s.size()) {
        const std::size_t end = end_of(s, at);
        if (end > i) break;
        at = end;
    }
    return at;
}

bool is_word(std::u16string_view s, std::size_t i, std::size_t end) {
    while (i < end) {
        const char32_t c = code_point(s, i);
        if (is_letter_or_digit(c)) return true;
        i += units(c);
    }
    return false;
}

}  // namespace

std::size_t snap_to_cluster(std::u16string_view s, std::size_t i) { return boundary_before(s, i, cluster_end); }
std::size_t next_cluster(std::u16string_view s, std::size_t i) { return i >= s.size() ? s.size() : cluster_end(s, snap_to_cluster(s, i)); }
std::size_t previous_cluster(std::u16string_view s, std::size_t i) { return i == 0 ? 0 : snap_to_cluster(s, std::min(i, s.size()) - 1); }

std::size_t count_clusters(std::u16string_view s) {
    std::size_t n = 0;
    for (std::size_t at = 0; at < s.size(); at = cluster_end(s, at)) n++;
    return n;
}

std::size_t cluster_offset(std::u16string_view s, std::size_t clusters) {
    std::size_t at = 0;
    while (clusters-- > 0 && at < s.size()) at = cluster_end(s, at);
    return at;
}

std::size_t next_word_end(std::u16string_view s, std::size_t i) {
    std::size_t start = std::min(i, s.size());
    for (std::size_t at = boundary_before(s, start, segment_end); at < s.size(); start = at) {
        at = segment_end(s, at);
        if (is_word(s, start, at)) return at;
    }
    return s.size();
}

std::size_t previous_word_start(std::u16string_view s, std::size_t i) {
    for (std::size_t end = std::min(i, s.size()); end > 0;) {
        const std::size_t start = boundary_before(s, end - 1, segment_end);
        if (is_word(s, start, end)) return start;
        end = start;
    }
    return 0;
}

std::pair<std::size_t, std::size_t> word_at(std::u16string_view s, std::size_t i) {
    if (s.empty()) return {0, 0};
    const std::size_t start = boundary_before(s, std::min(i, s.size() - 1), segment_end), end = segment_end(s, start);
    // Java takes every position behind a surrogate pair for a boundary, except behind the text's first: a word of
    // such letters selects from there on.
    const bool behind_pair = i > 2 && i < s.size() && is_low(s[i - 1]) && is_high(s[i - 2]);
    return {snap_to_cluster(s, behind_pair ? i : start), snap_to_cluster(s, end)};
}

std::size_t line_start(std::u16string_view s, std::size_t i) {
    const std::size_t newline = i == 0 ? std::u16string_view::npos : s.rfind(u'\n', i - 1);
    return newline == std::u16string_view::npos ? 0 : newline + 1;
}

std::size_t line_end(std::u16string_view s, std::size_t i) { return std::min(s.find(u'\n', i), s.size()); }

bool is_letter_or_digit(char32_t c) { return traits(c).letter_or_digit; }

bool right_to_left(std::u16string_view paragraph) {
    int isolates = 0;  // text inside them does not count
    for (std::size_t i = 0; i < paragraph.size();) {
        const char32_t c = code_point(paragraph, i);
        i += units(c);
        const int direction = traits(c).direction;
        if (c >= 0x2066 && c <= 0x2068) isolates++;
        else if (c == 0x2069) isolates = std::max(0, isolates - 1);
        else if (c == u'\n' || c == u'\r' || (c >= 0x1C && c <= 0x1E) || c == 0x85 || c == 0x2029) return false;
        else if (direction != 0 && isolates == 0) return direction == kStrongRight;
    }
    return false;
}

float TextLine::caret_x(std::u16string_view line, std::size_t i) const {
    i = snap_to_cluster(line, i);
    return i == 0 ? 0 : width(line.substr(0, i));
}

std::size_t TextLine::index_at(std::u16string_view line, float x) const {
    float left = 0;
    for (std::size_t at = 0; at < line.size();) {
        const std::size_t next = cluster_end(line, at);
        const float right = width(line.substr(0, next));
        if (x < (left + right) / 2.0f) return at;
        at = next;
        left = right;
    }
    return line.size();
}

// --- Rules ---------------------------------------------------------------------------------------------------------------

std::u16string TextRules::line_ends(std::u16string text) const {
    std::u16string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); i++) {
        const bool carriage_return = text[i] == u'\r';
        if (carriage_return && i + 1 < text.size() && text[i + 1] == u'\n') i++;
        if (!carriage_return && text[i] != u'\n') out += text[i];
        else if (multiline) out += u'\n';
    }
    return out;
}

std::u16string TextRules::filter(std::u16string text) const {
    const std::u16string s = line_ends(std::move(text));
    std::u16string out;
    for (std::size_t i = 0; i < s.size();) {
        const char32_t c = code_point(s, i);
        i += units(c);
        const bool control = c < 0x20 || (c >= 0x7F && c < 0xA0);
        if (c == u'\n' || (allowed != nullptr ? allowed(c) : !control)) append(out, c);
    }
    return out;
}

bool (*input_filter(std::string_view name))(char32_t) {
    static constexpr auto digit = [](char32_t c) { return c >= U'0' && c <= U'9'; };
    if (name == "ascii") return [](char32_t c) { return c >= 32 && c <= 126; };
    if (name == "digits") return digit;
    if (name == "integer") return [](char32_t c) { return digit(c) || c == U'-'; };
    if (name == "decimal") return [](char32_t c) { return digit(c) || c == U'-' || c == U'.' || c == U','; };
    if (name == "identifier") return [](char32_t c) { return is_letter_or_digit(c) || c == U'_' || c == U'-' || c == U'.'; };
    return nullptr;
}

// --- The model --------------------------------------------------------------------------------------------------------------

void TextEdit::set_text(std::u16string value) {
    cancel_composition();
    now_.text = rules.line_ends(std::move(value));
    now_.caret = now_.anchor = now_.text.size();
    goal_x_.reset();
    undo_.clear();
    redo_.clear();
    typing_ = false;
}

void TextEdit::place(std::size_t index, bool extend) {
    const std::size_t caret = snap_to_cluster(now_.text, index);
    select(extend ? now_.anchor : caret, caret);
}

void TextEdit::select(std::size_t anchor, std::size_t caret) {
    if (composing()) return;
    goal_x_.reset();
    typing_ = false;
    now_.anchor = snap_to_cluster(now_.text, anchor);
    now_.caret = snap_to_cluster(now_.text, caret);
}

void TextEdit::select_word(std::size_t index) {
    const auto [start, end] = word_at(now_.text, index);
    select(start, end);
}

void TextEdit::move(bool forward, bool extend, bool by_word) {
    const std::u16string& s = now_.text;
    if (has_selection() && !extend) place(forward ? selection_end() : selection_start(), false);
    else if (forward) place(by_word ? next_word_end(s, now_.caret) : next_cluster(s, now_.caret), extend);
    else place(by_word ? previous_word_start(s, now_.caret) : previous_cluster(s, now_.caret), extend);
}

void TextEdit::move_line(bool down, bool extend, const TextLine& line) {
    const std::u16string_view s = now_.text;
    const std::size_t start = line_start(s, now_.caret), end = line_end(s, now_.caret);
    if (composing() || (down ? end == s.size() : start == 0)) return;
    const float x = goal_x_ ? *goal_x_ : line.caret_x(s.substr(start, end - start), now_.caret - start);
    const std::size_t target = down ? end + 1 : line_start(s, start - 1);
    place(target + line.index_at(s.substr(target, line_end(s, target) - target), x), extend);
    goal_x_ = x;
}

void TextEdit::insert(std::u16string s, bool typing) {
    if (rules.read_only || composing()) return;
    std::u16string in = rules.filter(std::move(s));
    if (rules.max_length >= 0) in = fitting(in);
    if (in.empty() && !has_selection()) return;
    replace(selection_start(), selection_end(), in, typing && !has_selection() && count_clusters(in) == 1);
}

// As many whole clusters of `in` as the length limit leaves room for. Counted in place: at its ends it may join others.
std::u16string TextEdit::fitting(const std::u16string& in) const {
    const std::u16string head = now_.text.substr(0, selection_start()), tail = now_.text.substr(selection_end());
    const auto limit = static_cast<std::size_t>(rules.max_length), used = count_clusters(head + tail);
    for (std::size_t keep = std::min(limit - std::min(used, limit), count_clusters(in)); keep > 0; keep--) {
        std::u16string candidate = in.substr(0, cluster_offset(in, keep));
        if (count_clusters(head + candidate + tail) <= limit) return candidate;
    }
    return {};
}

void TextEdit::erase(bool forward, bool by_word) {
    if (rules.read_only || composing()) return;
    const std::u16string& s = now_.text;
    if (has_selection()) replace(selection_start(), selection_end(), {}, false);
    else if (forward && now_.caret < s.size()) replace(now_.caret, by_word ? next_word_end(s, now_.caret) : next_cluster(s, now_.caret), {}, false);
    else if (!forward && now_.caret > 0) replace(by_word ? previous_word_start(s, now_.caret) : previous_cluster(s, now_.caret), now_.caret, {}, false);
}

void TextEdit::replace(std::size_t start, std::size_t end, const std::u16string& in, bool typing) {
    if (!(typing && typing_)) push(undo_, now_);
    redo_.clear();
    now_.text.replace(start, end - start, in);
    now_.caret = now_.anchor = snap_to_cluster(now_.text, start + in.size());
    goal_x_.reset();
    typing_ = typing;
}

void TextEdit::push(History& h, State s) {
    constexpr std::size_t kSteps = 100;
    if (h.size() == kSteps) h.erase(h.begin());
    h.push_back(std::move(s));
}

void TextEdit::step(History& from, History& to) {
    if (composing() || from.empty()) return;
    push(to, std::exchange(now_, std::move(from.back())));
    from.pop_back();
    goal_x_.reset();
    typing_ = false;
}

void TextEdit::begin_composition() {
    if (composing() || rules.read_only) return;
    if (has_selection()) erase(false, false);
    typing_ = false;
    preedit_.emplace();
    preedit_cursor_ = 0;
}

void TextEdit::update_composition(std::u16string preedit, int cursor) {
    begin_composition();
    if (!composing()) return;
    preedit_cursor_ = std::min(static_cast<std::size_t>(std::max(cursor, 0)), preedit.size());
    preedit_ = std::move(preedit);
}

void TextEdit::commit_composition(std::u16string committed) {
    cancel_composition();
    insert(std::move(committed), false);
}

std::u16string TextEdit::shown() const { return preedit_ ? std::u16string(now_.text).insert(now_.caret, *preedit_) : now_.text; }

}  // namespace mason::ui
