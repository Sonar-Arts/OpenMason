// Batches of the ui_ops tool, and what its reading tools say of documents (apps/editor uidoc/op_batch.hpp, inspector.hpp; OpenMason #210):
// the lines of fixtures/editor/uidoc/*.ops, with the answers of the Java editor below each (UiDocOpsFixtureTest.java, which records them).
//
// With a folder as its argument it replays that one's files.

#include "omui.hpp"
#include "json.hpp"
#include "uidoc/inspector.hpp"
#include "uidoc/op_batch.hpp"
#include "uidoc/screen.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <regex>

#ifdef __linux__
constexpr bool kSameText = true;
#else
constexpr bool kSameText = false;  // another font rasterizer than the recordings'
#endif

using namespace mason::editor;
using namespace mason::editor::uidoc;

namespace {

std::string read(const fs::path& file) {
    if (std::optional<std::string> bytes = read_file(file)) return *std::move(bytes);
    throw std::runtime_error("cannot read " + to_utf8(file));
}

std::string digest(const std::string& bytes) { return author::Bytes(bytes).sha256().substr(0, 12); }

template <typename Strings>
std::string list(const Strings& all, const char* between = ",") {
    std::string out;
    for (const auto& s : all) out.append(out.empty() ? "" : between).append(s);
    return "[" + out + "]";
}

// Parts between blanks; "..." is a JSON text, and blanks inside of that or of brackets do not count.
Keys words(const std::string& line) {
    Keys out;
    std::string word;
    bool quoted = false;
    int depth = 0;
    for (std::size_t i = 0; i <= line.size(); i++) {
        const char c = i < line.size() ? line[i] : ' ';
        if (c == ' ' && !quoted && depth == 0) {
            if (!word.empty()) out.push_back(word.front() == '"' ? parse_json(word)->as_string() : word);
            word.clear();
            continue;
        }
        word += c;
        if (quoted && c == '\\') word += line[++i];
        else if (c == '"') quoted = !quoted;
        else if (!quoted && (c == '[' || c == '{')) depth++;
        else if (!quoted && (c == ']' || c == '}')) depth--;
    }
    return out;
}

// With its fields in the order they are in.
ui::Value in_order(const Value& v) {
    if (v.is_number()) return v.as_number(0);
    if (const bool* b = v.boolean()) return *b;
    if (const std::string* s = v.string()) return *s;
    if (const Array* a = v.array()) {
        ui::Array out;
        for (const Value& e : *a) out.push_back(in_order(e));
        return out;
    }
    if (const Object* o = v.object()) {
        ui::Object out;
        for (const auto& [key, field] : *o) out.emplace_back(key, in_order(field));
        return out;
    }
    return {};
}

std::string seen(const Value& v) {
    static const std::regex kBreak("\n *");
    return std::regex_replace(author::write_json(in_order(v)), kBreak, "");
}

class Replay {
public:
    explicit Replay(fs::path files) : files_(std::move(files)), project_(fs::temp_directory_path() / "editor_uidoc_op_replay") { fs::remove_all(project_); }
    ~Replay() {
        std::error_code ignored;
        fs::remove_all(project_, ignored);
    }
    Replay(const Replay&) = delete;
    Replay& operator=(const Replay&) = delete;

    std::string answer(const std::string& line) {
        if (doc_) doc_->message.clear();
        const std::optional<std::string> made = step(words(line));
        std::string now = state();
        const std::string said = !doc_ || doc_->message.empty() ? "" : " ! " + doc_->message;
        if (now == before_) now = ".";
        else before_ = now;
        std::string out = now + (made ? " -> " + *made : "") + said;
        for (std::size_t at = 0; (at = out.find('\n', at)) != std::string::npos;) out.replace(at, 1, "\\n");
        return out;
    }

private:
    std::string state() const {
        if (!doc_) return "-";
        const UiHistory& h = doc_->steps();
        return digest(author::write_omui(doc_->archive())) + (doc_->steps().dirty() ? "* " : " ") + std::to_string(h.undo_labels().size()) + "/" +
               std::to_string(h.redo_labels().size()) + " " + list(doc_->selection()) + (h.can_undo() ? " " + h.undo_label() : "");
    }

    fs::path file(const std::string& name) const {
        if (name.starts_with("ui:")) return fs::path(UI_DOCUMENTS) / name.substr(3);
        if (name.starts_with("game:")) return fs::path(MASON_GAME_FIXTURES) / name.substr(5);
        return files_ / name;
    }

    std::optional<std::string> step(const Keys& s) {
        const std::string& word = s.at(0);
        const auto show = [&](auto&&... how) {
            doc_ = std::make_unique<UiDocument>(how...);
            doc_->set_folder(context_.folder());
        };
        if (word.starts_with('[') || word.starts_with('{')) return batch(word);
        if (word == "open") show(file(s.at(2)));
        else if (word == "fresh") show(author::read_omui(read(file(s.at(2)))).archive, UiDocument::Origin::fresh);
        else if (word == "undo") return doc_->steps().undo() ? "true" : "false";
        else if (word == "redo") return doc_->steps().redo() ? "true" : "false";
        else if (word == "saved") doc_->steps().mark_saved();
        else if (word == "labels") return list(doc_->steps().undo_labels()) + " " + list(doc_->steps().redo_labels());
        else if (word == "put") put(s.at(1), read(file(s.at(2))));
        else if (word == "write") put(s.at(1), author::write_omui(doc_->archive()));
        else if (word == "remove") fs::remove(project_ / author::path_from(s.at(1)));
        else if (word == "files") return project_files();
        else if (word == "screen") lay_out(std::stof(s.at(1)), std::stof(s.at(2)), std::stof(s.at(3)));
        else if (word == "tree") return seen(inspect_tree(doc_->archive(), screen_.get(), s.at(1) == "1"));
        else if (word == "element") return ask([&] { return inspect_element(doc_->archive(), screen_.get(), s.at(1), s.at(2) == "1"); });
        else if (word == "sheets") return ask([&] { return inspect_sheets(doc_->archive(), screen_.get(), s.at(1) == "-" ? "" : s.at(1)); });
        else if (word == "sprites") return seen(inspect_sprites(doc_->archive(), context_.sources(), {}));
        else throw std::runtime_error("what is " + word);
        return std::nullopt;
    }

    std::string batch(const std::string& json) {
        try {
            const OpBatch b = OpBatch::parse_text(json);
            const OpSources sources{[this](const std::string& id) { return context_.component_rows(id); }, [this](const std::string& id) { return context_.component_archive(id); },
                                    &context_};
            if (!doc_->execute(b.command(sources))) return "failed " + std::to_string(b.failure()->op) + " " + b.failure()->name;
            std::string aliases;
            for (const auto& [name, keys] : b.aliases()) aliases += (aliases.empty() ? "" : ", ") + name + "=" + list(keys, ", ");
            return std::to_string(b.size()) + " {" + aliases + "}";
        } catch (const BadOps& e) {
            return "refused " + std::to_string(e.op) + " " + e.what() + " | " + (e.hint.empty() ? "null" : e.hint);
        }
    }

    void put(const std::string& relative, const std::string& bytes) {
        const fs::path to = project_ / author::path_from(relative);
        fs::create_directories(to.parent_path());
        author::write_file(to, bytes);
        context_.entries(true);
        if (doc_) doc_->set_folder(context_.folder());
    }

    std::string project_files() const {
        Keys out;
        for (const auto& f : fs::recursive_directory_iterator(project_)) {
            if (f.is_regular_file()) out.push_back(context_.relative(f.path()) + " " + digest(read(f.path())));
        }
        std::ranges::sort(out);
        return list(out);
    }

    void lay_out(float width, float height, float scale) {
        ScreenOptions options;
        options.sources = context_.sources();
        options.look.typeface = typeface_from(read(file("game:fonts/Minecraft.ttf")));
        screen_ = std::make_unique<Screen>(doc_->shared_archive(), std::move(options));
        screen_->layout({width, height, scale, 1});
    }

    template <typename Fn>
    static std::string ask(Fn&& question) {
        try {
            return seen(question());
        } catch (const std::invalid_argument& e) {
            return std::string("none: ") + e.what();
        }
    }

    const fs::path files_, project_;
    ProjectContext context_{[this] { return fs::is_directory(project_) ? project_ : fs::path(); }};
    std::unique_ptr<UiDocument> doc_;
    std::unique_ptr<Screen> screen_;
    std::string before_;
};

int replay(const fs::path& script) {
    std::ifstream in(script, std::ios::binary);
    Keys lines;
    for (std::string line; std::getline(in, line);) lines.push_back(line.ends_with('\r') ? line.substr(0, line.size() - 1) : line);
    Replay r(script.parent_path());
    int failures = 0;
    for (std::size_t i = 0; i < lines.size() && failures < 12; i++) {
        if (lines[i].empty() || lines[i].starts_with("#") || lines[i].starts_with("= ")) continue;
        std::string is;
        try {
            is = "= " + r.answer(lines[i]);
        } catch (const std::exception& e) {
            is = std::string("! ") + e.what();
        }
        const std::string recorded = i + 1 < lines.size() ? lines[i + 1] : "";
        if (is == recorded) continue;
        failures++;
        std::fprintf(stderr, "%s:%zu: %s\n  is       %s\n  recorded %s\n", to_utf8(script.filename()).c_str(), i + 1, lines[i].c_str(), is.c_str(), recorded.c_str());
    }
    return failures;
}

}  // namespace

int main(int argc, char** argv) {
    const fs::path folder = argc > 1 ? fs::path(argv[1]) : fs::path(MASON_EDITOR_FIXTURES) / "uidoc";
    int failures = 0, scripts = 0;
    std::vector<fs::path> files;
    for (const auto& f : fs::directory_iterator(folder)) if (f.path().extension() == ".ops") files.push_back(f.path());
    std::ranges::sort(files);
    for (const fs::path& f : files) {
        if (f.filename() == "op_screen.ops" && (!kSameText || !paint_problem().empty())) continue;  // it runs documents, and tells how large text is
        failures += replay(f);
        scripts++;
    }
    std::printf("%d files, %d differences\n", scripts, failures);
    return failures == 0 && scripts > 0 ? 0 : 1;
}
