// Replays what UiDoc*FixtureTest recorded from the Java editor (fixtures/editor/uidoc): a line that asks or edits, and below it, after
// "= ", what the Java classes answered. How the lines are put is told there.
#pragma once

#include "json.hpp"
#include "omui.hpp"
#include "sprites.hpp"
#include "uidoc/animation_commands.hpp"
#include "uidoc/clipboard.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/op_json.hpp"
#include "uidoc/override_commands.hpp"
#include "uidoc/timeline_session.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace mason::editor::uidoc::replay {

inline int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++::mason::editor::uidoc::replay::failures;                     \
        }                                                                   \
    } while (0)

// Numbers to the last bit are only held to where they were recorded: others round a sum of products once.
#if defined(__linux__) && defined(__x86_64__)
inline constexpr bool kSameNumbers = true;
#else
inline constexpr bool kSameNumbers = false;
#endif

// The size of text is that of the platform's font rasterizer; the recordings have FreeType's.
#ifdef __linux__
inline constexpr bool kSameText = true;
#else
inline constexpr bool kSameText = false;
#endif

inline const fs::path kFixtures = fs::path(MASON_EDITOR_FIXTURES) / "uidoc";

// --- Words -----------------------------------------------------------------------------------------------------

using Words = std::vector<std::string>;

inline Value json(const std::string& text) {
    std::string error;
    auto v = parse_json(text, &error);
    if (!v) throw std::logic_error(text + ": " + error);
    return std::move(*v);
}

// Parts between blanks. "..." is a JSON text, and blanks inside of that or of brackets do not count.
inline Words words(const std::string& line) {
    Words out;
    std::string word;
    bool quoted = false;
    int depth = 0;
    for (std::size_t i = 0; i <= line.size(); ++i) {
        const char c = i < line.size() ? line[i] : ' ';
        if (c == ' ' && !quoted && depth == 0) {
            if (!word.empty()) out.push_back(word.front() == '"' ? json(word).as_string() : word);
            word.clear();
            continue;
        }
        word += c;
        if (quoted && c == '\\') word += line[++i];
        else if (c == '"') quoted = !quoted;
        else if (!quoted && (c == '[' || c == '{')) ++depth;
        else if (!quoted && (c == ']' || c == '}')) --depth;
    }
    return out;
}

// The words from `from` on, taken apart at ";".
inline std::vector<Words> parts(const Words& s, std::size_t from) {
    std::vector<Words> out(1);
    for (std::size_t i = from; i < s.size(); ++i) {
        if (s[i] == ";") out.emplace_back();
        else out.back().push_back(s[i]);
    }
    return out;
}

inline int integer(const std::string& s) { return std::atoi(s.c_str()); }
inline double real(const std::string& s) { return std::strtod(s.c_str(), nullptr); }
inline float real32(const std::string& s) { return std::strtof(s.c_str(), nullptr); }
inline bool on(const std::string& s) { return s == "1"; }
inline std::string some(const std::string& s) { return s == "-" ? "" : s; }  // "-" is none
inline std::string truth(bool b) { return b ? "true" : "false"; }

inline std::optional<ui::Value> value(const std::string& s) {  // null removes
    if (s == "null") return std::nullopt;
    return document_value(json(s));
}

inline std::vector<std::string> texts(const Value& list) {
    std::vector<std::string> out;
    for (const Value& v : *list.array()) out.push_back(v.as_string());
    return out;
}
inline std::vector<std::string> texts(const std::string& s) { return texts(json(s)); }

template <typename Strings>
std::string list(const Strings& all) {
    std::string out = "[";
    for (const auto& s : all) out.append(out.size() > 1 ? "," : "").append(s);
    return out + "]";
}

// A part of a document as the format has it.
template <typename Read>
auto record(const std::string& s, Read&& read) {
    const ui::Value v = document_value(json(s));
    ui::RecordReader r(&v, {}, nullptr);
    return read(r);
}

// "ui:" is a document of engine-ui's tests, "game:" one of the game's, "editor:" another of these fixtures, anything else a file beside the scripts.
inline fs::path fixture(const std::string& name) {
    if (name.starts_with("ui:")) return fs::path(UI_DOCUMENTS) / name.substr(3);
    if (name.starts_with("editor:")) return fs::path(MASON_EDITOR_FIXTURES) / name.substr(7);
    if (name.starts_with("game:")) return fs::path(MASON_GAME_FIXTURES) / name.substr(5);
    return kFixtures / name;
}

inline std::string bytes_of(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return in ? std::move(out).str() : throw std::logic_error("no file " + to_utf8(file));
}

// --- Digests ---------------------------------------------------------------------------------------------------

inline std::string digest(const std::string& bytes) { return author::Bytes(bytes).sha256().substr(0, 12); }

// Sorted, without what is none or empty.
inline ui::Value compact(const ui::Value& v) {
    if (const ui::Array* a = v.array()) {
        ui::Array out;
        for (const ui::Value& i : *a) out.push_back(compact(i));
        return out;
    }
    if (v.object() == nullptr) return v;
    ui::Object out;
    for (const auto& [key, field] : *v.object()) {
        ui::Value c = compact(field);
        if (c.is_null() || (c.array() && c.array()->empty()) || (c.object() && c.object()->empty())) continue;
        out.emplace_back(key, std::move(c));
    }
    std::ranges::sort(out, {}, &ui::Field::first);
    return out;
}

// With its fields in the order they are in.
inline ui::Value in_order(const Value& v) {
    if (const Array* a = v.array()) {
        ui::Array out;
        for (const Value& i : *a) out.push_back(in_order(i));
        return out;
    }
    if (v.object() == nullptr) return document_value(v);
    ui::Object out;
    for (const auto& [key, field] : *v.object()) out.emplace_back(key, in_order(field));
    return out;
}

// What a document holds, with the digests of its files.
inline std::string content(author::Archive a) {
    for (author::ByteMap* files : {&a.assets, &a.editor, &a.extra}) {
        for (auto& [name, bytes] : *files) bytes = author::Bytes(digest(bytes.text()));
    }
    return author::write_json(compact(author::value_of(a)));
}

// Of the written file; after "~" of what the document holds, when it cannot be written.
inline std::string digest(const author::Archive& a) {
    try {
        return digest(author::write_omui(a));
    } catch (const ui::FormatError&) {
        return "~" + digest(content(a));
    }
}

// --- Files -----------------------------------------------------------------------------------------------------

// Whether an answer is that of Java, with its numbers a little off where they may be.
inline bool same(const std::string& java, const std::string& here) {
    if (java == here || kSameNumbers) return java == here;
    std::istringstream a(java), b(here);
    std::string x, y;
    while (a >> x) {
        if (!(b >> y)) return false;
        char *x_end = nullptr, *y_end = nullptr;
        const double m = std::strtod(x.c_str(), &x_end), n = std::strtod(y.c_str(), &y_end);
        const bool numbers = x_end == x.c_str() + x.size() && y_end == y.c_str() + y.size();
        if (x != y && !(numbers && std::abs(m - n) <= 1e-3 * std::max(1.0, std::abs(m)))) return false;
    }
    return !(b >> y);
}

using Answer = std::function<std::string(const std::string&)>;

// Asks for each line and compares with the "= " below it. What follows a difference would only say so again.
inline void replay(const fs::path& file, const Answer& answer, const std::function<void()>& differs = {}) {
    std::ifstream in(file, std::ios::binary);
    std::string line, question;
    int steps = 0;
    for (int number = 1; std::getline(in, line); ++number) {
        if (line.ends_with('\r')) line.pop_back();
        if (line.empty() || line.starts_with('#')) continue;
        if (!line.starts_with("= ")) {
            question = line;
            continue;
        }
        ++steps;
        std::string told;
        try {
            told = "= " + answer(question);
        } catch (const std::exception& e) {
            told = std::string("it throws: ") + e.what();
        }
        for (std::size_t at = 0; (at = told.find('\n', at)) != std::string::npos; at += 2) told.replace(at, 1, "\\n");
        if (same(line, told)) continue;
        std::fprintf(stderr, "%s:%d: after \"%s\"\n  Java %s\n  here %s\n", to_utf8(file.filename()).c_str(), number, question.c_str(), line.c_str(), told.c_str());
        if (differs) differs();
        ++failures;
        return;
    }
    std::printf("%s: %d\n", to_utf8(file.filename()).c_str(), steps);
    CHECK(steps > 0);
}

// Every file with that ending, each by an answerer of its own.
template <typename Make>
void replay_all(std::string_view ending, const Make& make) {
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(kFixtures)) {
        if (to_utf8(e.path()).ends_with(ending)) files.push_back(e.path());
    }
    std::ranges::sort(files);
    CHECK(!files.empty());
    for (const fs::path& f : files) {
        const auto steps = make();
        replay(f, [&](const std::string& line) { return steps->answer(line); }, [&] { steps->show_document(); });
    }
}

// --- Edits (*.steps) -------------------------------------------------------------------------------------------

class Steps {
public:
    virtual ~Steps() = default;

    std::string answer(const std::string& line) {
        if (doc_) doc_->message.clear();
        const std::optional<std::string> made = step(words(line));
        const std::string now = state();
        const std::string out = (now == before_ ? "." : now) + (made ? " -> " + *made : "") + (!doc_ || doc_->message.empty() ? "" : " ! " + doc_->message);
        before_ = now;
        return out;
    }

    // Behind a difference, with MASON_UIDOC_DUMP set to a file: what the document holds, to compare with what the recorder dumps.
    void show_document() const {
        if (const char* file = std::getenv("MASON_UIDOC_DUMP"); file != nullptr && doc_) std::ofstream(file, std::ios::binary) << content(doc_->archive());
    }

protected:
    using DocPtr = std::shared_ptr<UiDocument>;

    const ui::Node& root() const { return doc_->root(); }

    // "@7": the element at that place of the document, counted around.
    std::string id(const std::string& word) const {
        if (!word.starts_with('@')) return word;
        const std::size_t slash = std::min(word.find('/'), word.size());
        const Keys all = ids(root());
        return all[static_cast<std::size_t>(integer(word.substr(1, slash - 1))) % all.size()] + word.substr(slash);
    }
    Keys keys(const std::string& word) const {
        if (!word.starts_with('[')) return {id(word)};
        Keys out = texts(word);
        for (std::string& k : out) k = id(k);
        return out;
    }
    Place at(const Words& s, std::size_t from) const {  // parent, slot or "-", index or "end"
        return {id(s[from]), some(s[from + 1]), s[from + 2] == "end" ? kLast : integer(s[from + 2])};
    }

    virtual void show(const std::string& name, DocPtr d) { doc_ = docs_[name] = std::move(d); }

    virtual std::string state() {
        if (!doc_) return "-";
        const UiHistory& h = doc_->steps();
        return digest(doc_->archive()) + (doc_->unsaved() ? "* " : " ") + std::to_string(h.undo_labels().size()) + "/" + std::to_string(h.redo_labels().size()) + " " +
               list(doc_->selection()) + (h.can_undo() ? " " + h.undo_label() : "");
    }

    // What the line gave, or none.
    virtual std::optional<std::string> step(const Words& s) {
        if (const std::optional<Command> c = command(s)) return doc_->execute(*c), std::nullopt;
        const std::string& what = s[0];
        if (what == "open") show(s[1], std::make_shared<UiDocument>(fixture(s[2])));
        else if (what == "fresh") show(s[1], std::make_shared<UiDocument>(author::read_omui(bytes_of(fixture(s[2]))).archive, UiDocument::Origin::fresh));
        else if (what == "doc") doc_ = docs_.at(s[1]);
        else if (what == "file") CHECK(author::write_omui(doc_->archive()) == bytes_of(fixture(s[1])));
        else if (what == "keep") kept_[s[1]] = doc_->shared_archive();
        else if (what == "undo") return truth(doc_->history().undo());
        else if (what == "redo") return truth(doc_->history().redo());
        else if (what == "end") doc_->end_interaction();
        else if (what == "saved") doc_->history().mark_saved();
        else if (what == "checkpoint") checkpoints_[s[1]] = doc_->checkpoint();
        else if (what == "rollback") return truth(doc_->roll_back(checkpoints_.at(s[1])));
        else if (what == "fill") {
            for (int n = 0; n < integer(s[1]); ++n) doc_->execute(set_display_name("Name " + std::to_string(n))), doc_->end_interaction();
        } else if (what == "labels") return list(doc_->steps().undo_labels()) + " " + list(doc_->steps().redo_labels());
        else if (what == "earlier") {
            std::vector<std::string> all;
            for (const ArchivePtr& a : doc_->steps().earlier()) all.push_back(digest(*a));
            return list(all);
        } else if (what == "title") return doc_->title();
        else if (what == "select") doc_->select(keys(s[1]));
        else if (what == "toggle") doc_->toggle(id(s[1]));
        else if (what == "add") doc_->add_to_selection(id(s[1]));
        else if (what == "prune") doc_->prune_selection([gone = texts(s[1])](const std::string& k) { return std::ranges::find(gone, k) == gone.end(); });
        else if (what == "primary") return doc_->primary().empty() ? "null" : doc_->primary();
        else if (what == "copy") return copy(s);
        else if (what == "fromtext") return elements_from_text(some(s[1])) ? "something" : "nothing";
        else if (auto told = ask_tree(s)) return told;
        else return timeline_step(s);
        return std::nullopt;
    }

    virtual std::optional<Command> command(const Words& s) {
        if (s[0] == "both") {  // label ; command ; command ...
            const std::vector<Words> all = parts(s, 1);
            std::vector<Command> steps;
            for (std::size_t i = 1; i < all.size(); ++i) steps.push_back(command(all[i]).value());
            return compound(all[0][0], std::move(steps));
        }
        if (auto c = node_command(s)) return c;
        if (auto c = document_command(s)) return c;
        return clip_command(s);
    }

    DocPtr doc_;
    std::map<std::string, DocPtr> docs_;
    std::map<std::string, ArchivePtr> kept_;
    std::optional<author::Archive> clipboard_;

private:
    static Declarations declarations(const Value& v) { return clearing_fields(v); }

    std::optional<std::string> ask_tree(const Words& s) const {
        const std::string& what = s[0];
        if (what == "ids") return list(ids(root()));
        if (what == "where") {
            const std::optional<Place> p = locate(root(), id(s[1]));
            return (p ? p->parent + " " + (p->slot.empty() ? "-" : p->slot) + " " + std::to_string(p->index) : "nowhere") + " " + list(path_to(root(), id(s[1])));
        }
        if (what == "topmost") return list(topmost(root(), keys(s[1])));
        if (what == "contains") return truth(contains(root(), id(s[1]), id(s[2])));
        if (what == "holds") return truth(accepts_children(s[1]));
        if (what != "under") return std::nullopt;
        std::vector<std::string> targets;
        for (const ui::Override& o : overrides_under(*find(root(), id(s[1]))->instance, some(s[2]))) targets.push_back(o.target);
        return list(targets);
    }

    std::string copy(const Words& s) {
        std::optional<author::Archive> made = copy_elements(doc_->archive(), keys(s[1]));
        if (!made) return "nothing";
        const std::string text = to_text(*made);
        std::string out = std::to_string(made->document.root->children.size()) + " " + digest(*made) + " " +
                          (text.empty() ? "no text" : digest(text) + " " + digest(elements_from_text(text).value()));
        clipboard_ = std::move(made);
        return out;
    }

    std::optional<Command> node_command(const Words& s) const {
        const std::string& what = s[0];
        if (what == "create") {
            Change init;
            if (s.size() > 5) {
                init = [v = json(s[5])](ui::Node& n) {
                    if (v.find("props")) n.props.clear(), declare(n.props, declarations(v["props"]));
                    if (v.find("style")) n.style.clear(), declare(n.style, declarations(v["style"]));
                    if (v.find("classes")) n.classes = ui::sorted_unique(texts(v["classes"]));
                };
            }
            return create_node(s[1], at(s, 2), init);
        }
        if (what == "insert") return insert_node(s[1], ui::read_node(document_value(json(s[2]))), at(s, 3));
        if (what == "delete") return delete_nodes(keys(s[1]));
        if (what == "move") return move_nodes(keys(s[1]), at(s, 2));
        if (what == "reorder") return reorder(id(s[1]), integer(s[2]));
        if (what == "toend") return reorder_to_end(id(s[1]), on(s[2]));
        if (what == "duplicate") return duplicate(keys(s[1]));
        if (what == "wrap") return wrap(keys(s[1]), s[2]);
        if (what == "rename") return rename_node(id(s[1]), some(s[2]));
        if (what == "prop") return set_prop(keys(s[1]), s[2], value(s[3]));
        if (what == "style") return set_style(keys(s[1]), s[2], value(s[3]));
        if (what == "styles") return set_style(keys(s[1]), declarations(json(s[2])), s[3]);
        if (what == "classes") return set_classes(id(s[1]), texts(s[2]));
        if (what == "source") return set_data_source(id(s[1]), some(s[2]));
        if (what == "bind") {
            if (s[3] == "null") return set_binding(id(s[1]), s[2], std::nullopt);
            const ui::Value node = ui::Object{{"id", "n"}, {"type", "Box"}, {"bindings", ui::Array(1, document_value(json(s[3])))}};
            return set_binding(id(s[1]), s[2], ui::read_node(node)->bindings.at(0));
        }
        if (what == "param") return set_param(id(s[1]), s[2], value(s[3]));
        if (what == "oprop") return override_prop(id(s[1]), s[2], value(s[3]));
        if (what == "ostyle") return override_style(id(s[1]), declarations(json(s[2])), s[3]);
        if (what == "oclasses") return override_classes(id(s[1]), texts(s[2]), texts(s[3]));
        if (what == "oreset") return reset_override(id(s[1]));
        return std::nullopt;
    }

    std::optional<Command> document_command(const Words& s) {
        const std::string& what = s[0];
        const auto type = [](const std::string& word) { return ui::from_word<ui::ValueType>(word).value(); };
        const auto dependency = [](const std::string& row) { return record(row, author::read_dependency); };
        const auto entry = [](const std::string& name, const std::string& text) {
            return Command{"Editor entry", [name, text](Edit& e) { e.doc.editor.insert_or_assign(name, author::Bytes(text)); }};
        };
        if (what == "displayname") return set_display_name(s[1]);
        if (what == "cparam") return set_component_param(s[1], type(s[2]), value(s[3]), integer(s[4]));
        if (what == "nocparam") return remove_component_param(s[1]);
        if (what == "cevent") {
            std::vector<ui::Param> args;
            const Value all = json(s[2]);
            for (const Value& p : *all.array()) args.push_back({(*p.array())[0].as_string(), type((*p.array())[1].as_string())});
            return set_component_event(s[1], args);
        }
        if (what == "nocevent") return remove_component_event(s[1]);
        if (what == "cslot") return set_component_slot(s[1], id(s[2]));
        if (what == "nocslot") return remove_component_slot(s[1]);
        if (what == "host") return set_host_requirement(s[1] == "provider", s[2], s[3] == "-" ? std::nullopt : std::optional(integer(s[3])), on(s[4]));
        if (what == "sheet") return add_style_sheet(s[1]);
        if (what == "attach") return attach_style_sheet(s[1], on(s[2]));
        if (what == "movesheet") return move_style_sheet(s[1], integer(s[2]));
        if (what == "rule") {
            ui::ValueMap style;
            declare(style, declarations(json(s[3])));
            return add_rule(s[1], s[2], style);
        }
        if (what == "norule") return remove_rule(s[1], integer(s[2]));
        if (what == "moverule") return move_rule(s[1], integer(s[2]), integer(s[3]));
        if (what == "selector") return set_rule_selector(s[1], integer(s[2]), s[3]);
        if (what == "declare") return set_rule_declaration(s[1], integer(s[2]), s[3], value(s[4]));
        if (what == "transition") {
            if (s[4] == "null") return set_rule_transition(s[1], integer(s[2]), s[3], std::nullopt);
            const ui::Value rule = ui::Object{{"selector", "a"}, {"transitions", ui::Array(1, document_value(json(s[4])))}};
            const ui::Value sheet = ui::Object{{"id", "s"}, {"rules", ui::Array(1, rule)}};
            return set_rule_transition(s[1], integer(s[2]), s[3], ui::read_sheet(sheet)->rules.at(0).transitions.at(0));
        }
        if (what == "variable") return set_variable(s[1], s[2], value(s[3]));
        if (what == "codebehind") return set_code_behind(some(s[1]));
        if (what == "script") return set_script(s[1], s[2]);
        if (what == "newcodebehind") return create_code_behind(s[1], s[2]);
        if (what == "graphs") return replace_graphs(*kept_.at(s[1]), s[2] == "-" ? nullptr : kept_.at(s[2]));
        if (what == "dependency") return ensure_dependency(dependency(s[1]));
        if (what == "instance") {
            std::vector<author::Dependency> rows;
            const Value all = json(s[2]);
            for (const Value& r : *all.array()) rows.push_back(dependency(write_json(r)));
            return add_instance(s[1], rows, at(s, 3));
        }
        if (what == "renameasset") {
            try {
                return asset_edit(author::rename(doc_->archive(), s[1], s[2]));
            } catch (const ui::FormatError& e) {
                return Command{"Rename", [why = reason(e)](Edit&) { throw Refused(why); }};
            }
        }
        if (what == "plan") {  // worked out now, done by "planned"
            planned_.insert_or_assign(s[1], author::rename(doc_->archive(), s[2], s[3]));
            return Command{"Nothing", [](Edit&) {}};
        }
        if (what == "planned") return asset_edit(planned_.at(s[1]));
        if (what == "editor") return entry(s[1], s[2]);
        return std::nullopt;
    }

    // --- Clips and the timeline ---

    static ui::Easing::Curve curve(const std::string& word) { return ui::from_word<ui::Easing::Curve>(word).value(); }
    static KeyId key(const Words& s) { return {{s[1], s[2]}, real(s[3])}; }  // target, property, time
    static KeyIds key_ids(const std::string& s) {
        KeyIds out;
        const Value all = json(s);
        for (const Value& k : *all.array()) out.push_back({{(*k.array())[0].as_string(), (*k.array())[1].as_string()}, (*k.array())[2].as_number(0)});
        return out;
    }

    static ui::Clip clip_edit(ui::Clip c, const Words& s) {
        const std::string& what = s[0];
        if (what == "duration") return with_duration(std::move(c), real(s[1]));
        if (what == "loop") return with_loop(std::move(c), s[1] == "loop" ? ui::Loop::kLoop : s[1] == "ping_pong" ? ui::Loop::kPingPong : ui::Loop::kOnce);
        if (what == "rename") return renamed(std::move(c), s[1]);
        if (what == "track") return add_track(std::move(c), s[1], s[2]);
        if (what == "notrack") return remove_track(std::move(c), {s[1], s[2]});
        if (what == "key") return set_key(std::move(c), {s[1], s[2]}, real(s[3]), value(s[4]).value(), s[5] == "-" ? std::nullopt : std::optional(curve(s[5])));
        if (what == "ease") return set_easing(std::move(c), key(s), curve(s[4]));
        if (what == "curve") {
            const Value b = json(s[4]);
            if (b.is_null()) return set_curve(std::move(c), key(s), std::nullopt);
            Bezier four{};
            for (std::size_t i = 0; i < 4; ++i) four[i] = (*b.array())[i].as_number(0);
            return set_curve(std::move(c), key(s), four);
        }
        if (what == "value") return set_value(std::move(c), key(s), value(s[4]).value());
        if (what == "nokey") return remove_keys(std::move(c), {key(s)});
        if (what == "movekeys") return move_keys(c, key_ids(s[1]), real(s[2])).clip;
        if (what == "event") return add_event(std::move(c), real(s[1]), s[2]);
        if (what == "noevent") return remove_event(std::move(c), integer(s[1]));
        if (what == "moveevent") return move_event(std::move(c), integer(s[1]), real(s[2]));
        throw std::logic_error("what is " + what);
    }

    static std::optional<Command> clip_command(const Words& s) {
        const std::string& what = s[0];
        const auto machine = [](ui::RecordReader& r) { return ui::read_state_machine(r); };
        if (what == "clip") return add_clip(s[1], real(s[2]));
        if (what == "renameclip") return rename_clip(s[1], s[2]);
        if (what == "removeclip") return remove_clip(s[1]);
        if (what == "putclip") return put_clip(record(s[1], [](ui::RecordReader& r) { return ui::read_clip(r); }));
        if (what == "machine") return add_state_machine(s[1], s[2] == "interaction", some(s[3]));
        if (what == "putmachine") return put_state_machine(record(s[1], machine), some(s[2]));
        if (what == "nomachine") return remove_state_machine(s[1]);
        if (what != "c") return std::nullopt;
        std::vector<Words> all = parts(s, 1);  // clip, merge key, label ; edit ; edit ...
        const Words about = all[0];
        all.erase(all.begin());
        return edit_clip(about[2], about[0], some(about[1]), [all](const ui::Clip& before) {
            ui::Clip c = before;
            for (const Words& edit : all) c = clip_edit(std::move(c), edit);
            return c;
        });
    }

    static std::string listed(const KeyIds& all) {
        std::vector<std::string> out;
        for (const KeyId& k : all) out.push_back(k.track.target + "|" + k.track.property + "|" + ui::java_text(k.time));
        return list(out);
    }

    std::string timeline() {
        const TimelineSession& t = sessions_[doc_.get()];
        return listed(t.selection) + " " + (t.selected_track ? t.selected_track->target + "|" + t.selected_track->property : "-") + " " + ui::java_text(t.playhead());
    }

    std::string gesture(const std::optional<Command>& c) {
        if (!c) return "nothing to do";
        doc_->execute(*c);
        return timeline();
    }

    std::optional<std::string> timeline_step(const Words& s) {
        const std::string& what = s[0];
        TimelineSession& t = sessions_[doc_.get()];
        const auto clip = [&]() -> const ui::Clip& { return doc_->archive().animations.at(s[1]); };
        if (what == "at") return t.set_playhead(real(s[1])), std::nullopt;
        if (what == "keys") return t.selection = key_ids(s[1]), timeline();
        if (what == "track") return t.selected_track = s[1] == "-" ? std::nullopt : std::optional(TrackId{s[1], s[2]}), std::nullopt;
        if (what == "retain") {
            const auto& all = doc_->archive().animations;
            const auto found = all.find(s[1]);
            return t.retain(found == all.end() ? nullptr : &found->second), timeline();
        }
        if (what == "deletekeys") return gesture(t.delete_selected(clip()));
        if (what == "copykeys") {
            const int copied = t.copy(clip());
            return std::to_string(copied) + " " + truth(TimelineSession::can_paste());
        }
        if (what == "pastekeys") return gesture(t.paste(clip()));
        if (what == "keyhere") return gesture(t.key_at_playhead(clip(), {s[2], s[3]}, nullptr));
        if (what == "easekeys") return gesture(t.set_easing(clip(), curve(s[2])));
        if (what == "valueat") {
            const std::optional<ui::Value> v = value_at(clip(), {s[2], s[3]}, real(s[4]), nullptr);
            return v ? author::write_json(*v) : "none";
        }
        if (what == "movedkeys") {
            try {
                return listed(move_keys(clip(), t.selection, real(s[2])).keys);
            } catch (const std::invalid_argument& e) {
                return e.what();
            }
        }
        if (what == "paste") return doc_->execute(paste(clipboard_.value(), at(s, 1))), std::nullopt;
        throw std::logic_error("what is " + what);
    }

    std::map<std::string, UiHistory::Checkpoint> checkpoints_;
    std::map<const UiDocument*, TimelineSession> sessions_;
    std::map<std::string, author::AssetEdit> planned_;
    std::string before_;
};

}  // namespace mason::editor::uidoc::replay
