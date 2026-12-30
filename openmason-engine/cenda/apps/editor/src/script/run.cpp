#include "script/run.hpp"

namespace mason::editor::script {

namespace {

struct Failed {  // takes the model back
    Result::Error error;
};

Whole op_of(const BadBatch& e) { return e.op >= 0 ? Whole(e.op) : std::nullopt; }

void do_script(Commands& c, const Script& script, const Value& batch, const RunOptions& options, Result& out) {
    try {
        if (script.language == Language::ops) run_batch(batch, c);
        else out.output = run_lua(c, script.source, options.longest);
    } catch (const BadBatch& e) {
        throw Failed{{e.what(), e.hint, op_of(e), std::nullopt}};
    } catch (const ScriptError& e) {
        throw Failed{{e.what(), e.hint, std::nullopt, e.line}};
    }
}

// What waited until the script went well. The UI document first: it can be taken back, a file cannot.
void finish(Commands& c, Result& out) {
    try {
        out.ui = c.ui.finish();
        out.files = c.anim.write_files();
        for (std::string& f : c.canvas.write_files()) out.files.push_back(std::move(f));
    } catch (const CommandError& e) {
        throw Failed{{e.what(), e.hint, std::nullopt, std::nullopt}};
    }
}

void run_on(MeshDocument::Edit& e, const Script& script, const Value& batch, const Surroundings& around, const RunOptions& options, Result& out) {
    Commands c(e, around);
    med_defer_begin(e.model());  // the mesh is derived once, at the end
    bool deferred = true;
    const auto derive = [&] {
        deferred = false;
        e.check(med_defer_end(e.model(), e.change()));
    };
    try {
        do_script(c, script, batch, options, out);
        c.textures.finish();
        e.check(med_derive(e.model(), e.change()));
        derive();
        out.summary = c.model.summary();
        finish(c, out);
        if (options.trace) out.trace = c.trace.ops();
        c.canvas.finish();
    } catch (...) {
        c.ui.roll_back();
        c.canvas.roll_back();
        if (deferred) med_defer_end(e.model(), e.change());
        throw;
    }
}

}  // namespace

Value Result::value() const {
    Object out{{"ok", ok()}};
    if (error) {
        Object e{{"error", error->message}};
        if (!error->hint.empty()) e.emplace_back("hint", error->hint);
        if (error->op) e.emplace_back("opIndex", *error->op);
        if (error->line) e.emplace_back("line", *error->line);
        out.emplace_back("error", std::move(e));
        return out;
    }
    if (!summary.is_null()) out.emplace_back("summary", summary);
    if (!output.empty()) out.emplace_back("stdout", output);
    if (trace) out.emplace_back("opsTrace", *trace);
    if (!files.empty()) out.emplace_back("files", Array(files.begin(), files.end()));
    if (ui) out.emplace_back("ui", *ui);
    return out;
}

Result check(std::string_view ops) {
    Result out;
    try {
        read_batch(ops);
    } catch (const BadBatch& e) {
        out.error = Result::Error{e.what(), e.hint, op_of(e), std::nullopt};
    }
    return out;
}

Result run(MeshDocument& model, const Script& script, const Surroundings& around, const RunOptions& options) {
    Result out;
    try {
        const Value batch = script.language == Language::ops ? read_batch(script.source) : Value();
        model.seal();
        model.edit("Run Script", [&](MeshDocument::Edit& e) { run_on(e, script, batch, around, options, out); });
        return out;
    } catch (const BadBatch& e) {
        out.error = Result::Error{e.what(), e.hint, op_of(e), std::nullopt};
    } catch (const Failed& f) {
        out.error = f.error;
    } catch (const std::exception& e) {
        out.error = Result::Error{std::string("Script failed: ") + e.what(), "", std::nullopt, std::nullopt};
    }
    Result failed;
    failed.error = std::move(out.error);
    return failed;
}

std::unique_ptr<MeshDocument> empty_model(const std::string& name) {
    auto out = std::make_unique<MeshDocument>(name, blank_model(name));
    out->edit("Empty", [](MeshDocument::Edit& e) { e.check(med_part_remove(e.model(), 0, e.change())); });
    return out;
}

}  // namespace mason::editor::script
