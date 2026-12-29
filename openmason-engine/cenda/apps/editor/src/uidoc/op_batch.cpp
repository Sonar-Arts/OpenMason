#include "uidoc/op_batch.hpp"

#include "uidoc/op_catalog.hpp"
#include "validate.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <charconv>

namespace mason::editor::uidoc {

namespace {

std::string trimmed(std::string_view s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= ' ') s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= ' ') s.remove_suffix(1);
    return std::string(s);
}

int version_of(const Value& v) {
    if (const bool* b = v.boolean()) return *b ? 1 : 0;
    if (const std::string* s = v.string()) {
        const std::string digits = trimmed(*s);
        int n = kOpsVersion;
        const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), n);
        return error == std::errc() && end == digits.data() + digits.size() ? n : kOpsVersion;
    }
    return static_cast<int>(v.as_integer(kOpsVersion));
}

// "$x" is only known behind the op that is given "as": "x".
void check_reference(int i, const std::string& key, const Names& known) {
    if (!key.starts_with('$')) return;
    const std::string alias(head_of(std::string_view(key).substr(1)));
    if (known.contains(alias)) return;
    throw BadOps(i, "'" + key + "' refers to $" + alias + ", which no earlier op binds",
                 "bind it first with \"as\":\"" + alias + "\" on a create, add_instance, duplicate or wrap");
}

void check_field(int i, const Op& op, const std::string& field, const Value& value, const Names& known) {
    if (field == "op") return;
    if (field == "as") {
        if (!op.binds) throw BadOps(i, op.name + " creates nothing to bind with \"as\"");
        if (value.string() == nullptr || !author::is_local_id(*value.string())) throw BadOps(i, "\"as\" must be a name like \"title\" (letters, digits, _ -)");
        return;
    }
    const std::optional<Shape> shape = op.shape(field);
    if (!shape) throw BadOps(i, op.name + " has no field '" + field + "'", op.usage());
    if (!accepts(*shape, value)) throw BadOps(i, op.name + "." + field + " must be " + std::string(expected(*shape)), op.usage());
    if (*shape != Shape::key && *shape != Shape::keys) return;
    if (const Array* keys = value.array()) for (const Value& k : *keys) check_reference(i, text_of(k), known);
    else check_reference(i, text_of(value), known);
}

void check_op(int i, const Value& o, Names& known) {
    const std::string at = "ops[" + std::to_string(i) + "]";
    if (o.object() == nullptr) throw BadOps(i, at + " must be an object {\"op\":...}");
    const std::string name = text_or_none(o, "op");
    const Op* op = find_op(name);
    if (op == nullptr) {
        const std::string_view near = closest_op(name);
        throw BadOps(i, (blank(name) ? at + " has no \"op\"" : "Unknown op '" + name + "'") + (near.empty() ? "" : " (did you mean '" + std::string(near) + "'?)"),
                     "ops: " + op_names());
    }
    for (const auto& [field, value] : *o.object()) check_field(i, *op, field, value, known);
    for (const std::string& field : op->required) if (o.find(field) == nullptr) throw BadOps(i, name + " needs '" + field + "'", op->usage());
    if (op->check) {
        try {
            op->check(o);
        } catch (const std::invalid_argument& e) {
            throw BadOps(i, name + ": " + e.what(), op->usage());
        }
    }
    if (given(o, "as")) known.insert(text(o, "as"));
}

// What the writer would refuse the document for, each once. Without the place inside the entry: an old error must not look new because
// an op moved the node it is about.
std::vector<std::string> writer_errors(author::Archive doc) {
    author::infer_features(doc);
    ui::Findings findings;
    author::validate(doc, findings);
    std::vector<std::string> out;
    for (const ui::Finding& f : findings.list) {
        std::string line = f.message + " (" + f.entry + ")";
        if (f.is_error() && std::ranges::find(out, line) == out.end()) out.push_back(std::move(line));
    }
    return out;
}

std::string new_errors(const author::Archive& doc, const std::vector<std::string>& before) {
    std::string out;
    for (const std::string& line : writer_errors(doc)) {
        if (std::ranges::find(before, line) == before.end()) out += (out.empty() ? "" : "; ") + line;
    }
    return out;
}

}  // namespace

OpBatch OpBatch::parse(const Value& batch) {
    const Array* ops = batch.array();
    std::string label;
    if (batch.object() != nullptr) {
        if (const int version = version_of(batch["version"]); version != kOpsVersion) {
            throw BadOps(-1, "Unsupported UI op batch version " + std::to_string(version), "this build reads version " + std::to_string(kOpsVersion));
        }
        ops = batch["ops"].array();
        if (const std::string* l = batch["label"].string()) label = blank(*l) ? "" : trimmed(*l);
    } else if (ops == nullptr) {
        throw BadOps(-1, "An op batch is an object {\"ops\":[...]} or an array of ops");
    }
    if (ops == nullptr || ops->empty()) throw BadOps(-1, "The batch has no ops", "\"ops\" is a non-empty array of {\"op\":...}; ops: " + op_names());
    Names known;
    for (std::size_t i = 0; i < ops->size(); i++) check_op(static_cast<int>(i), (*ops)[i], known);
    return {*ops, std::move(label)};
}

OpBatch OpBatch::parse_text(std::string_view json) {
    if (blank(json)) return parse({});  // no batch
    std::string error;
    const std::optional<Value> v = parse_json(json, &error);
    if (!v) throw BadOps(-1, "Op batch is not valid JSON: " + error, "expected {\"ops\":[{\"op\":\"create\",\"type\":\"Label\",...}]}");
    return parse(*v);
}

std::vector<std::string> OpBatch::names() const {
    std::vector<std::string> out;
    for (const Value& o : ops_) out.push_back(text(o, "op"));
    return out;
}

std::string OpBatch::label() const {
    if (!label_.empty()) return label_;
    return "Agent: " + (ops_.size() == 1 ? text(ops_.front(), "op") : std::to_string(ops_.size()) + " edits");
}

Command OpBatch::command(OpSources sources) const {
    return {label(), [ops = ops_, sources = std::move(sources), r = run_](Edit& e) { run(ops, sources, *r, e); }};
}

void OpBatch::run(const std::vector<Value>& ops, const OpSources& sources, Run& r, Edit& e) {
    r = {};
    const auto fail = [&](std::size_t i, const std::string& why) {
        const std::string name = text(ops[i], "op");
        r.failure = Failure{static_cast<int>(i), name, why};
        throw Refused("op " + std::to_string(i) + " (" + name + "): " + why);
    };
    const std::vector<std::string> before = writer_errors(e.doc);
    std::vector<author::Archive> after;
    OpScope scope(e, r.aliases, sources);
    for (std::size_t i = 0; i < ops.size(); i++) {
        try {
            find_op(text(ops[i], "op"))->apply(scope, ops[i]);
        } catch (const std::exception& why) {
            fail(i, why.what());
        }
        if (given(ops[i], "as")) r.aliases.insert_or_assign(text(ops[i], "as"), e.selection);
        after.push_back(e.doc);
    }
    // A document that cannot be saved fails now, at the op that broke it, and not at the next save.
    if (new_errors(e.doc, before).empty()) return;
    for (std::size_t i = 0; i < after.size(); i++) {
        if (const std::string errors = new_errors(after[i], before); !errors.empty()) fail(i, "the document would not save: " + errors);
    }
}

}  // namespace mason::editor::uidoc
