#include "script/headless.hpp"

#include "agent/json_text.hpp"
#include "script/library.hpp"
#include "script/run.hpp"

#include <algorithm>
#include <charconv>
#include <ostream>

namespace mason::editor::script {

namespace {

constexpr const char* kUsage = R"(usage: openmason --script <file.lua|file.json> --out <model.omo>
                  [--validate] [--timeout <seconds>] [--trace] [--json]
  --script    modeling script (.lua = Lua om API, .json = op batch)
  --out       output .omo path (omit with --validate)
  --validate  check the script without writing anything (JSON batches only)
  --timeout   Lua execution timeout in seconds (default 30)
  --trace     include the normalized ops trace in --json output
  --json      print the machine-readable result to stdout
)";

struct Wishes {
    std::string script, out;
    bool validate = false, json = false, help = false;
    RunOptions run;
};

Wishes read(std::span<const std::string> arguments) {
    Wishes w;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& a = arguments[i];
        const auto next = [&]() -> const std::string& {
            if (++i >= arguments.size()) throw std::invalid_argument(a + " needs a value");
            return arguments[i];
        };
        if (a == "--script") w.script = next();
        else if (a == "--out") w.out = next();
        else if (a == "--validate") w.validate = true;
        else if (a == "--trace") w.run.trace = true;
        else if (a == "--json") w.json = true;
        else if (a == "--timeout") {
            const std::string& seconds = next();
            int n = 0;
            const auto [end, error] = std::from_chars(seconds.data(), seconds.data() + seconds.size(), n);
            if (error != std::errc() || end != seconds.data() + seconds.size()) throw std::invalid_argument("For input string: \"" + seconds + "\"");
            w.run.longest = std::chrono::seconds(n);
        } else if (a == "--help" || a == "-h") {
            w.help = true;
            return w;
        } else {
            throw std::invalid_argument("Unknown argument: " + a);
        }
    }
    if (w.script.empty()) throw std::invalid_argument("--script is required");
    if (w.out.empty() && !w.validate) throw std::invalid_argument("--out is required (or pass --validate)");
    return w;
}

Script load(const fs::path& file) {
    const std::string name = lower(to_utf8(file.filename()));
    if (name.ends_with(".py")) throw std::invalid_argument(python_retired(to_utf8(file.filename())));
    if (!name.ends_with(".lua") && !name.ends_with(".json")) throw std::invalid_argument("cannot infer language from '" + name + "' — use a .lua or .json script");
    auto source = read_file(file);
    if (!source) throw std::invalid_argument("cannot read script: " + to_utf8(file));
    return {name.ends_with(".json") ? Language::ops : Language::lua, *std::move(source)};
}

std::optional<Result::Error> write(const MeshDocument& model, const std::string& out) {
    if (model.state()->triangles == 0) {
        return Result::Error{"Nothing to save: the model has no visible geometry", "create at least one visible part before writing", {}, {}};
    }
    const fs::path file = normalized(from_utf8(lower(out).ends_with(".omo") ? out : out + ".omo"));
    std::error_code e;
    if (fs::is_directory(file.parent_path(), e) && write_file(file, model.bytes())) return std::nullopt;
    return Result::Error{"Failed to write " + out, "check the directory exists and is writable", {}, {}};
}

void report(const Result& r, const Wishes& w, std::ostream& out, std::ostream& err) {
    if (w.json) {
        Value v = r.value();
        if (r.ok() && !w.validate) v.set("out", w.out);
        out << agent::compact_json(v) << '\n';
    } else if (!r.ok()) {
        err << "error: " << r.error->message;
        if (r.error->op) err << " (op " << *r.error->op << ')';
        if (r.error->line) err << " (line " << *r.error->line << ')';
        err << '\n';
        if (!r.error->hint.empty()) err << "hint: " << r.error->hint << '\n';
    } else if (w.validate) {
        out << "valid\n";
    } else {
        const Value& t = r.summary["totals"];
        out << "wrote " << w.out << " — " << t["parts"].as_integer(0) << " parts, " << t["vertices"].as_integer(0) << " vertices, " << t["faces"].as_integer(0) << " faces\n";
        for (const std::string& f : r.files) out << "wrote " << f << '\n';
        if (!blank(r.output)) out << "--- script output ---\n" << r.output << '\n';
    }
}

}  // namespace

bool wants_headless(std::span<const std::string> arguments) {
    return std::ranges::any_of(arguments, [](const std::string& a) { return a == "--script" || a == "--out" || a == "--validate"; });
}

int run_headless(std::span<const std::string> arguments, std::ostream& out, std::ostream& err) {
    Wishes w;
    try {
        w = read(arguments);
    } catch (const std::invalid_argument& e) {
        err << "error: " << e.what() << '\n' << kUsage;
        return 1;
    }
    if (w.help) {
        err << kUsage;
        return 0;
    }
    Result result;
    try {
        const Script script = load(from_utf8(w.script));
        if (w.validate) {
            if (script.language == Language::ops) result = check(script.source);
            else result.error = Result::Error{"validate-only is not supported for Lua scripts", "run against a scratch document instead, or use a JSON op batch", {}, {}};
        } else {
            const auto model = empty_model(to_utf8(from_utf8(w.out).stem()));
            result = run(*model, script, {.folder = normalized(from_utf8(w.out)).parent_path()}, w.run);
            if (result.ok()) result.error = write(*model, w.out);
        }
    } catch (const std::exception& e) {
        err << "error: " << e.what() << '\n';
        return 1;
    }
    report(result, w, out, err);
    return result.ok() ? 0 : 1;
}

}  // namespace mason::editor::script
