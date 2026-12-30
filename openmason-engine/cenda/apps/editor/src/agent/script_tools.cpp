#include "agent/args.hpp"
#include "agent/model_desk.hpp"
#include "agent/script_desk.hpp"
#include "agent/services.hpp"
#include "script/run.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

constexpr int kSeconds = 30, kMostSeconds = 300;

// om.ui: the tools for UI documents, so that a script and a batch of theirs come to the same.
class OpenDocuments final : public script::UiTarget {
public:
    OpenDocuments(const ToolGroup& tools, ScriptDesk& desk) : tools_(tools), desk_(desk) {}

    Value apply(const script::Text& document, const Value& batch) override {
        before_.clear();
        for (const auto& d : desk_.ui_documents()) before_.push_back({d, d->checkpoint(), d->revision()});
        Value out;
        try {
            out = ask("ui_ops", document, {{"ops", batch}});
        } catch (const Refusal& e) {  // what the tool adds for its own callers goes without saying here
            std::string why = e.what();
            if (constexpr std::string_view more = " (nothing was applied)"; why.ends_with(more)) why.resize(why.size() - more.size());
            throw Refusal(why);
        }
        const auto changed = std::ranges::find_if(before_, [](const Before& b) { return b.document->revision() != b.revision; });
        if (changed != before_.end()) out.set("doc", changed->document->id());
        else if (document) out.set("doc", *document);
        return out;
    }

    Value read(const script::Text& document, std::string_view what, const script::Text& key, bool flag) override {
        if (what == "documents") return ask("ui_documents", {}, {});
        if (what == "tree") return ask("ui_tree", document, {{"internals", flag}});
        return ask("ui_get", document, {{"key", key ? Value(*key) : Value()}, {"computed", flag}});
    }

    void roll_back() override {
        for (const Before& b : before_) {
            if (b.document->revision() != b.revision) b.document->roll_back(b.steps);
        }
        before_.clear();
    }

private:
    struct Before {
        std::shared_ptr<uidoc::UiDocument> document;
        uidoc::UiHistory::Checkpoint steps;
        std::uint64_t revision;
    };
    Value ask(std::string_view tool, const script::Text& document, Object arguments) const {
        if (document) arguments.emplace_back("doc", *document);
        const auto at = std::ranges::find(tools_.tools, tool, &Tool::name);
        return at->run(arguments).value.value_or(Value());
    }

    const ToolGroup& tools_;
    ScriptDesk& desk_;
    std::vector<Before> before_;
};

class Scripts {
public:
    explicit Scripts(const Services& s) : main_(s.main), models_(s.models), desk_(s.scripts), uis_(std::make_shared<const ToolGroup>(ui_tools(s))) {}

    Reply run(script::Language language, const std::string& source, int seconds, bool trace) const {
        const script::RunOptions options{trace, std::chrono::seconds(std::clamp(seconds, 1, kMostSeconds))};
        return main_.run([&]() -> Reply { return run({language, source}, options).value(); });
    }

private:
    static script::Result refused(const std::string& why) {
        script::Result out;
        out.error = script::Result::Error{why, "", {}, {}};
        return out;
    }

    script::Result run(const script::Script& s, const script::RunOptions& options) const {
        if (!models_) return refused("Editor not initialized");
        if (models_->busy()) return refused("busy: somebody is dragging or cutting in the model editor — try again when it is done");
        script::Surroundings around{.live = true};
        std::optional<OpenDocuments> documents;
        if (desk_) {
            around.texture = desk_->texture();
            around.ui = &documents.emplace(*uis_, *desk_);
        }
        std::shared_ptr<MeshDocument> model = models_->model();
        if (!model || model->state()->parts.empty()) {
            // One that only edits UI documents leaves the models alone.
            if (s.language == script::Language::lua && script::only_edits_ui(s.source)) {
                if (!model) model = script::empty_model("Script");
            } else {
                models_->create();
                model = models_->model();
            }
        }
        if (!model) return refused("No model is open and none could be created");
        return script::run(*model, s, around, options);
    }

    MainThread& main_;
    ModelDesk* models_;
    ScriptDesk* desk_;
    std::shared_ptr<const ToolGroup> uis_;
};

}  // namespace

ToolGroup script_tools(const Services& s) {
    ToolGroup g = contract_group("scripting.run");
    const Scripts all(s);
    g.handle("run_lua_script", [all](const Value& a) {
        return all.run(script::Language::lua, need_text(a, "source"), int_or(a, "timeout_sec", kSeconds), flag_or(a, "include_trace", false));
    });
    g.handle("run_model_ops", [all](const Value& a) { return all.run(script::Language::ops, need_text(a, "ops"), kSeconds, flag_or(a, "include_trace", false)); });
    g.handle("validate_model_ops", [](const Value& a) -> Reply { return script::check(need_text(a, "ops")).value(); });
    return g;
}

}  // namespace mason::editor::agent
