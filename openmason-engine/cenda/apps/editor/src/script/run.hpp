// One run of a script on a model: a single step to undo, or, when it fails, nothing at all.
#pragma once

#include "script/lua_frontend.hpp"
#include "script/op_batch.hpp"

namespace mason::editor::script {

enum class Language { lua, ops };

struct Script {
    Language language = Language::lua;
    std::string source;
};

struct RunOptions {
    bool trace = false;  // the ops it did, in the result
    std::chrono::milliseconds longest{30'000};
};

struct Result {
    struct Error {
        std::string message, hint;
        Whole op, line;
    };
    std::optional<Error> error;  // none: it went well
    Value summary;               // of the model, afterwards
    std::string output;
    std::optional<Array> trace;
    std::vector<std::string> files;  // that it wrote
    std::optional<Value> ui;         // what its edits of a UI document came to

    bool ok() const { return !error; }
    Value value() const;  // {ok, error: {error, hint, opIndex, line}, summary, stdout, opsTrace, files, ui} without what is not there
};

// Of a batch without running it.
Result check(std::string_view ops);

// On the thread of the model. The files of a script are written, and the open texture and UI document get their step, only when all of it went well.
Result run(MeshDocument& model, const Script& script, const Surroundings& around, const RunOptions& options);

// A model without anything in it, for a run without an editor.
std::unique_ptr<MeshDocument> empty_model(const std::string& name);

}  // namespace mason::editor::script
