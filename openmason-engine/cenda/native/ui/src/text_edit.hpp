// Editing one text: caret-safe positions, what a field accepts, caret, selection, undo and composition
// (docs/ui-program/ui-input.md section 7). Indices count UTF-16 units, as the public API does; no elements here.
#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mason::ui {

std::u16string utf16(std::string_view utf8);
std::string utf8(std::u16string_view utf16);

// --- Positions --------------------------------------------------------------------------------------------------

// A caret only sits between grapheme clusters, so nothing ever splits a surrogate pair, an emoji sequence, a flag, a
// combining sequence, a Hangul syllable or CRLF. Clusters and words are those of Java's BreakIterator (text_tables.hpp).
// Every index may lie anywhere; one past the end counts as the end.
std::size_t snap_to_cluster(std::u16string_view s, std::size_t i);  // back to the boundary at or before it
std::size_t next_cluster(std::u16string_view s, std::size_t i);
std::size_t previous_cluster(std::u16string_view s, std::size_t i);
std::size_t count_clusters(std::u16string_view s);
std::size_t cluster_offset(std::u16string_view s, std::size_t clusters);  // where the first `clusters` end
// A word is a segment with a letter or digit in it; moving by words skips the others.
std::size_t next_word_end(std::u16string_view s, std::size_t i);
std::size_t previous_word_start(std::u16string_view s, std::size_t i);
// The word, or run of other characters, at `i`.
std::pair<std::size_t, std::size_t> word_at(std::u16string_view s, std::size_t i);
std::size_t line_start(std::u16string_view s, std::size_t i);
std::size_t line_end(std::u16string_view s, std::size_t i);  // before its newline

bool is_letter_or_digit(char32_t c);
bool right_to_left(std::u16string_view paragraph);  // by its first strong character

// How one line of an element's text measures, in device pixels: `width` is the advance of a line's beginning. The
// painter and pointer input share it, so a click lands on the character drawn there.
struct TextLine {
    std::function<float(std::u16string_view)> width;
    float line_height = 0, ascent = 0;

    float caret_x(std::u16string_view line, std::size_t i) const;
    std::size_t index_at(std::u16string_view line, float x) const;  // the nearest boundary
};

// --- What a field accepts -----------------------------------------------------------------------------------------

struct TextRules {
    int max_length = -1;                  // in clusters; negative: unlimited
    bool (*allowed)(char32_t) = nullptr;  // null: everything but control characters
    bool multiline = false, read_only = false;

    // A multi-line text has only \n as line ends, a single line drops them.
    std::u16string line_ends(std::u16string text) const;
    // Line ends, then without every code point that is not allowed.
    std::u16string filter(std::u16string text) const;
};
// The rule of a TextField's inputFilter; null for any.
bool (*input_filter(std::string_view name))(char32_t);

// --- The model -------------------------------------------------------------------------------------------------------

// Edits do nothing when read-only, and nothing but composition itself happens while composing. Undo steps are whole
// states; consecutive typing is one step.
class TextEdit {
public:
    TextRules rules;

    const std::u16string& text() const { return now_.text; }
    std::size_t caret() const { return now_.caret; }
    std::size_t selection_start() const { return std::min(now_.caret, now_.anchor); }
    std::size_t selection_end() const { return std::max(now_.caret, now_.anchor); }
    bool has_selection() const { return now_.caret != now_.anchor; }
    std::u16string selected() const { return now_.text.substr(selection_start(), selection_end() - selection_start()); }

    void set_text(std::u16string value);  // from outside: ends a composition, clears the history

    void place(std::size_t index, bool extend);
    void select(std::size_t anchor, std::size_t caret);
    void select_all() { select(0, now_.text.size()); }
    void select_word(std::size_t index);
    void move(bool forward, bool extend, bool by_word);
    void move_line(bool down, bool extend, const TextLine& line);  // keeps its x across shorter lines

    void insert(std::u16string s, bool typing);
    void erase(bool forward, bool by_word);  // the selection, else what lies before or after the caret
    void undo() { step(undo_, redo_); }
    void redo() { step(redo_, undo_); }

    // The preedit shows at the caret and is no part of the text until it is committed.
    void begin_composition();
    void update_composition(std::u16string preedit, int cursor);
    void commit_composition(std::u16string committed);
    void cancel_composition() { preedit_.reset(); }
    bool composing() const { return preedit_.has_value(); }
    std::size_t preedit_length() const { return preedit_ ? preedit_->size() : 0; }
    std::u16string shown() const;  // with the preedit in place
    std::size_t shown_caret() const { return now_.caret + (preedit_ ? preedit_cursor_ : 0); }

private:
    struct State {
        std::u16string text;
        std::size_t caret = 0, anchor = 0;
    };
    using History = std::vector<State>;
    static void push(History& h, State s);
    void step(History& from, History& to);
    void replace(std::size_t start, std::size_t end, const std::u16string& in, bool typing);
    std::u16string fitting(const std::u16string& in) const;

    State now_;
    History undo_, redo_;
    bool typing_ = false;  // the last change was typing: the next one joins its step
    std::optional<float> goal_x_;
    std::optional<std::u16string> preedit_;
    std::size_t preedit_cursor_ = 0;
};

}  // namespace mason::ui
