#include "script/ui_commands.hpp"

#include "uidoc/op_batch.hpp"

namespace mason::editor::script {

UiTarget& UiCommands::need() {
    if (!target_) {
        throw CommandError("om.ui edits UI documents in the live Open Mason UI Editor",
                           "run the script in the tool (run_lua_script) with a UI document open (ui_new / ui_open)");
    }
    return *target_;
}

void UiCommands::use(const Text& document) {
    if (!ops_.empty()) throw CommandError("om.ui.use() must come before the first om.ui edit", "one script run edits one UI document");
    document_ = document && !blank(*document) ? document : std::nullopt;
}

void UiCommands::label(const Text& text) { label_ = text && !blank(*text) ? Text(trimmed(*text)) : std::nullopt; }

void UiCommands::queue(const Value& op) {
    ops_.push_back(op);
    try {
        uidoc::OpBatch::parse(ops_);
    } catch (const uidoc::BadOps& e) {
        ops_.pop_back();
        const std::string name = op["op"].as_string("?");
        std::string why = e.what();
        if (why.starts_with("ops[")) why.erase(0, why.find("] ") + 2);
        if (why.starts_with(name + ": ")) why.erase(0, name.size() + 2);
        throw CommandError("om.ui." + name + ": " + why, e.hint);
    }
}

Value UiCommands::batch() const {
    Object out{{"version", uidoc::kOpsVersion}};
    if (label_) out.emplace_back("label", *label_);
    out.emplace_back("ops", ops_);
    return out;
}

Value UiCommands::read(std::string_view what, const Text& key, bool flag) { return need().read(document_, what, key, flag); }

std::optional<Value> UiCommands::finish() {
    if (ops_.empty() || done_) return std::nullopt;
    UiTarget& t = need();
    try {
        Value out = t.apply(document_, batch());
        done_ = true;
        return out;
    } catch (const std::exception& e) {
        throw CommandError(std::string("om.ui: ") + e.what());
    }
}

void UiCommands::roll_back() {
    if (done_ && target_) target_->roll_back();
    done_ = false;
}

}  // namespace mason::editor::script
