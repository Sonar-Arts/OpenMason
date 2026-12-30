// openmason validate, pack, unpack, upgrade, export and import against the Java UiArchiveTool: fixtures/ui_author/archives/steps.json has what
// was done in a folder and what the tool said and wrote then. Its files are the ones of UI_DOCUMENTS; `posix`: not on Windows.
#include "editor_uidoc_files.hpp"
#include "json.hpp"
#include "uidoc/archive_commands.hpp"

#include <algorithm>
#include <map>
#include <sstream>

using namespace mason::editor;
using namespace mason::editor::uidoc::test;
namespace author = mason::ui::author;
using Json = mason::ui::Value;

namespace {

using Files = std::map<std::string, std::string>;  // hash by name

Files files_below(const fs::path& folder) {
    Files out;
    for (const auto& e : fs::recursive_directory_iterator(folder)) {
        if (e.is_regular_file() && !e.is_symlink()) out[with_slashes(e.path().lexically_relative(folder))] = author::Bytes(content_of(e.path())).sha256();
    }
    return out;
}

std::string text(const Json& v, std::string_view key) {
    const Json* f = v.field(key);
    return f == nullptr || f->string() == nullptr ? std::string() : *f->string();
}

// Paths in what was said as they are recorded.
std::string said(std::string s, const fs::path& here) {
    const std::string folder = to_utf8(here);
    for (std::size_t at = s.find(folder); at != std::string::npos; at = s.find(folder)) s.replace(at, folder.size(), "<here>");
#ifdef _WIN32
    std::ranges::replace(s, '\\', '/');
#endif
    return s;
}

void run(const Json& step, const std::vector<std::string>& arguments, const fs::path& here) {
    const Files before = files_below(here);
    std::ostringstream out, err;
    CHECK(uidoc::wants_archives(arguments));
    const int code = uidoc::run_archives(arguments, out, err);
    bool same = code == static_cast<int>(*step.field("exit")->number()) && said(out.str(), here) == text(step, "out") && said(err.str(), here) == text(step, "err");
    Files expected = before;
    for (const auto& [name, hash] : *step.field("files")->object()) {
        if (hash.is_null()) expected.erase(name);
        else expected[name] = *hash.string();
    }
    same &= files_below(here) == expected;
    if (same) return;
    ++failures;
    std::fprintf(stderr, "openmason");
    for (const std::string& a : arguments) std::fprintf(stderr, " %s", a.c_str());
    std::fprintf(stderr, ": %d\n%s%sinstead of\n%s%s", code, out.str().c_str(), err.str().c_str(), text(step, "out").c_str(), text(step, "err").c_str());
}

void replay() {
    mason::ui::Findings problems;
    const auto steps = author::parse_json(content_of(fs::path(MASON_EDITOR_FIXTURES).parent_path() / "ui_author/archives/steps.json"), "steps.json", problems);
    CHECK(steps && steps->array()->size() > 50);
    if (!steps) return;
    const Folder folder;
    const fs::path here = fs::canonical(folder.path), back = fs::current_path();
    fs::current_path(here);
    for (const Json& step : *steps->array()) {
#ifdef _WIN32
        if (step.field("posix") != nullptr) continue;
#endif
        if (const Json* arguments = step.field("run")) {
            std::vector<std::string> all;
            for (const Json& a : *arguments->array()) all.push_back(*a.string());
            run(step, all, here);
        } else if (step.field("copy") != nullptr) {
            put_file(text(step, "to"), content_of(fs::path(UI_DOCUMENTS) / text(step, "copy")));
        } else if (step.field("write") != nullptr) {
            put_file(text(step, "write"), text(step, "text"));
        } else if (step.field("cut") != nullptr) {
            fs::resize_file(text(step, "cut"), static_cast<std::uintmax_t>(*step.field("bytes")->number()));
        } else if (step.field("remove") != nullptr) {
            fs::remove(text(step, "remove"));
        } else {
            fs::create_symlink(text(step, "to"), text(step, "link"));
        }
    }
    fs::current_path(back);
}

void what_is_a_command() {
    const auto wants = [](std::vector<std::string> arguments) { return uidoc::wants_archives(arguments); };
    CHECK(wants({"validate"}) && !wants({}) && !wants({"model.omo"}) && !wants({"--validate", "x.json"}) && !wants({"model.omo", "pack"}));
}

}  // namespace

int main() {
    replay();
    what_is_a_command();
    if (failures == 0) std::puts("editor_uidoc_archives: ok");
    return failures == 0 ? 0 : 1;
}
