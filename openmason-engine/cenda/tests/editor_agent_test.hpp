// The tools of agents without a window (apps/editor/src/agent, OpenMason #9): what they work on, and calls recorded from the Java editor.
//
// tests/fixtures/editor/agent/<name>.json: {"calls": [{"tool", "args", "answer": {"value"} or {"error"}, "ignore": [..], "eps": 1e-6, "why": ".."}]}. The answers are the Java editor's, but
// for those with a "why": there it was agreed that this editor answers otherwise, and "answer" is its own. Never record the others from here.
// "{home}" is the folder of the run, "{project}" the project's in it; "$name" stands for what an earlier call gave ("keep": {"name": "path.in.answer"}); random ids are equal when they stand at the same places.
// On Windows the paths in the answers are compared with slashes, and "/etc/..", "/tmp/..", "/proc/no/.." (outside of every folder an agent may use) lie in a folder beside "{home}".
#pragma once

#include "agent/json_text.hpp"
#include "agent/model_desk.hpp"
#include "agent/project_desk.hpp"
#include "agent/services.hpp"
#include "core/document.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <regex>
#include <set>

namespace agent_test {

using namespace mason::editor;
using namespace mason::editor::agent;

inline std::atomic<int> failures = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++agent_test::failures;                                                  \
        }                                                                            \
    } while (0)

// What the Model workspace does, without one.
class HeadlessModels final : public ModelDesk {
public:
    DocumentSet documents;
    Choice chosen;
    ShapePreview shown;

    std::shared_ptr<MeshDocument> model() override {
        for (const auto& d : documents.all()) {
            if (d.get() == documents.active()) return std::static_pointer_cast<MeshDocument>(d);
        }
        return nullptr;
    }
    bool busy() override { return model() && model()->busy(); }
    Choice choice() override { return chosen; }
    void choose(const Choice& c) override { chosen = c; }
    ShapePreview* preview() override { return &shown; }
    void create() override {
        documents.add(std::make_shared<MeshDocument>("New Model", blank_model("New Model")));
        chosen = {}, shown = {};
    }
    bool open(const fs::path& file, std::string* error) override {
        if (const Document* const there = documents.find(file)) return documents.activate(there), true;
        return attempt(error, [&] { documents.add(std::make_shared<MeshDocument>(file)); });
    }
    bool create(const std::string& name, std::string_view omo, std::string* error) override {
        return attempt(error, [&] { documents.add(std::make_shared<MeshDocument>(name, omo)); });
    }

private:
    bool attempt(std::string* error, const std::function<void()>& what) {
        try {
            what();
        } catch (const std::exception& e) {
            if (error) *error = e.what();
            return false;
        }
        chosen = {}, shown = {};
        return true;
    }
};

struct Headless {
    fs::path home;  // empty at the beginning; gone at the end
    const fs::path folder;  // of the project that is open, in `home`
    MainThread main;
    WritePolicy policy = WritePolicy::never_ask;
    FileWriter files;
    HeadlessModels models;
    Services services;

    // A recording whose project lies somewhere else says where.
    explicit Headless(const std::string& name, fs::path where = "projects/T")
        : home(fresh(name)), folder(std::move(where)),
          files(main, WriteSandbox({[this] { return home / folder; }, {}, [this] { return home / ".openmason/exports"; }}), [this] { return policy; }, nullptr, nullptr),
          services{.main = main, .files = files, .models = &models} {
        fs::create_directories(project());
    }
    ~Headless() {
        std::error_code e;
        fs::remove_all(home, e);
    }
    fs::path project() const { return home / folder; }

private:
    static fs::path fresh(const std::string& name) {
        const fs::path p = WriteSandbox::canonical(fs::temp_directory_path() / ("mason-agent-" + name));
        fs::remove_all(p);
        fs::create_directories(p);
        return p;
    }
};

// The tools of a group that a test has no use for.
inline void leave_out(ToolGroup& group) {
    for (Tool& t : group.tools) {
        if (!t.run) t.run = [name = t.name](const Value&) -> Reply { throw Refusal("not in this test: " + name); };
    }
}

inline Value call(const ToolBox& box, const std::string& tool, const Value& args) {
    const Tool* const t = box.find(tool);
    if (!t) return Object{{"error", "no tool " + tool}};
    try {
        const Reply r = t->run(args);
        Object out;
        if (r.value) out.emplace_back("value", *r.value);
        if (r.picture) out.emplace_back("picture", true);
        return out;
    } catch (const std::exception& e) {
        return Object{{"error", e.what()}};
    }
}

// Runs the calls of a fixture and says what is another answer than the recorded one.
class Replay {
public:
    Replay(const ToolBox& box, fs::path home) : box_(box), home_(to_utf8(home)) {
        if (!kWindows) return;
        fs::create_directories(from_utf8(outside_ + "/etc"));
        for (const char* const file : {"/etc/hostname", "/etc/passwd", "/proc"}) write_file(from_utf8(outside_ + file), "");  // nothing can be made below the last
    }
    ~Replay() {
        std::error_code e;
        if (kWindows) fs::remove_all(from_utf8(outside_), e);
    }
    Replay(const Replay&) = delete;
    Replay& operator=(const Replay&) = delete;

    void run(const fs::path& fixture) {
        const auto text = read_file(fixture);
        const Value all = text ? parse_json(*text).value_or(Value()) : Value();
        const Array* const calls = all["calls"].array();
        CHECK(calls && !calls->empty());
        if (!calls) return;
        const std::string name = to_utf8(fixture.stem());
        for (std::size_t i = 0; i < calls->size(); ++i) {
            const Value& c = (*calls)[i];
            const Value got = plain(call(box_, c["tool"].as_string(), fill(c["args"])), c["keep"]);
            ignore_.clear();
            if (const Array* const a = c["ignore"].array()) {
                for (const Value& v : *a) ignore_.push_back(as_pattern(v.as_string())), ignore_.push_back(as_pattern("value." + v.as_string()));
            }
            eps_ = c["eps"].as_number(1e-6);
            wrong_.clear();
            compare(c["answer"], got, "");
            if (wrong_.empty()) continue;
            ++failures;
            std::fprintf(stderr, "%s, call %zu: %s %s\n", name.c_str(), i, c["tool"].as_string().c_str(), compact_json(c["args"]).substr(0, 300).c_str());
            for (std::size_t k = 0; k < std::min<std::size_t>(wrong_.size(), 8); ++k) std::fprintf(stderr, "    %s\n", wrong_[k].c_str());
        }
    }

private:
#ifdef _WIN32
    static constexpr bool kWindows = true;
#else
    static constexpr bool kWindows = false;
#endif

    static std::regex as_pattern(const std::string& path) {
        std::string out;
        for (const char c : path) out += c == '*' ? std::string(".*") : std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? std::string(1, c) : std::string("\\") + c;
        return std::regex(out);
    }
    static std::string replaced(std::string s, const std::string& what, const std::string& with) {
        for (std::size_t at = 0; !what.empty() && (at = s.find(what, at)) != std::string::npos; at += with.size()) s.replace(at, what.size(), with);
        return s;
    }

    Value fill(const Value& v) const {
        if (const std::string* const s = v.string()) {
            if (s->starts_with('$')) {
                if (const auto kept = kept_.find(s->substr(1)); kept != kept_.end()) return kept->second;
            }
            if (kWindows && (*s == "/etc" || s->starts_with("/etc/") || s->starts_with("/tmp/"))) return outside_ + *s;
            // With slashes also on Windows: some lie in the text of a script.
            const std::string home = with_slashes(from_utf8(home_));
            const std::string text = replaced(replaced(*s, "{project}", home + "/projects/T/T"), "{home}", home);
            return kWindows ? replaced(text, "/proc/no/", outside_ + "/proc/no/") : text;
        }
        if (const Array* const a = v.array()) {
            Array out;
            for (const Value& e : *a) out.push_back(fill(e));
            return out;
        }
        if (const Object* const o = v.object()) {
            Object out;
            for (const auto& [k, e] : *o) out.emplace_back(k, fill(e));
            return out;
        }
        return v;
    }

    Value plain(const Value& got, const Value& keep) {
        if (const Object* const names = keep.object()) {
            for (const auto& [name, path] : *names) kept_[name] = got["value"].at_pointer("/" + replaced(path.as_string(), ".", "/"));
        }
        return plain(got);
    }
    Value plain(const Value& v) {
        if (const std::string* const s = v.string()) return plain_text(*s);
        if (const Array* const a = v.array()) {
            Array out;
            for (const Value& e : *a) out.push_back(plain(e));
            return out;
        }
        if (const Object* const o = v.object()) {
            Object out;
            for (const auto& [k, e] : *o) out.emplace_back(plain_text(k), plain(e));
            return out;
        }
        return v;
    }
    std::string plain_text(const std::string& given) {
        static const std::regex id("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"), time(R"(\d{4}-\d\d-\d\dT\d\d:\d\d(:\d\d)?(\.\d+)?Z?)");
        std::string s = replaced(given, home_, "{home}");
        if (kWindows) {
            s = replaced(s, with_slashes(from_utf8(home_)), "{home}");
            if (s.contains("{home}")) s = replaced(replaced(s, "\\", "/"), "{home}-outside", "");
        }
        std::string out;
        std::size_t at = 0;
        for (std::sregex_iterator m(s.begin(), s.end(), id), end; m != end; ++m) {
            out += s.substr(at, static_cast<std::size_t>(m->position()) - at) + "<id" + std::to_string(ids_.try_emplace(m->str(), ids_.size() + 1).first->second) + ">";
            at = static_cast<std::size_t>(m->position() + m->length());
        }
        return std::regex_replace(out + s.substr(at), time, "<time>");
    }

    void compare(const Value& want, const Value& got, const std::string& path) {
        for (const std::regex& r : ignore_) {
            if (std::regex_match(path, r)) return;
        }
        const std::string at = path.empty() ? path : path + ".";
        if (want.object() && got.object()) {
            for (const auto& [k, v] : *want.object()) compare(v, got[k], at + k);
            for (const auto& [k, v] : *got.object()) {
                if (!want.find(k)) compare(Value(), v, at + k);
            }
        } else if (want.array() && got.array() && want.array()->size() == got.array()->size()) {
            for (std::size_t i = 0; i < want.array()->size(); ++i) compare((*want.array())[i], (*got.array())[i], at + std::to_string(i));
        } else if (want.is_number() && got.is_number()) {
            const double a = want.as_number(0), b = got.as_number(0);
            if (std::abs(a - b) > eps_ * std::max(1.0, std::max(std::abs(a), std::abs(b)))) differs(path, want, got);
        } else if (!(want == got)) {
            differs(path, want, got);
        }
    }
    void differs(const std::string& path, const Value& want, const Value& got) {
        wrong_.push_back((path.empty() ? "(all)" : path) + ": recorded " + compact_json(want).substr(0, 500) + " | got " + compact_json(got).substr(0, 500));
    }

    const ToolBox& box_;
    std::string home_, outside_ = with_slashes(from_utf8(home_)) + "-outside";
    std::map<std::string, Value> kept_;
    std::map<std::string, std::size_t> ids_;
    std::vector<std::regex> ignore_;
    std::vector<std::string> wrong_;
    double eps_ = 1e-6;
};

inline fs::path fixtures() { return fs::path(MASON_EDITOR_FIXTURES) / "agent"; }

}  // namespace agent_test
