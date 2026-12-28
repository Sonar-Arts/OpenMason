// Hosts as data and the static checks, as operations.
#include "contracts.hpp"
#include "ops.hpp"
#include "references.hpp"
#include "script_check.hpp"

#include <set>

namespace mason::ui::author {

namespace {

constexpr const char* kSeverities[] = {"ERROR", "WARNING", "INFO"};

Requirements requirements_from(const Value& v) {  // a manifest's fields
    RecordReader r(&v, {}, nullptr);
    return {r.optional_int("uiApi", 1, 0, kMaxVersion), r.text("layoutSemantics"), r.texts("requires"), read_hosts(r, "hostApis"), read_hosts(r, "providers")};
}

Value fixture_value(const Fixture& f) {
    static constexpr const char* kPolicies[] = {"REJECT_WHILE_PENDING", "CANCEL_PREVIOUS", "PARALLEL"};
    Array roots, actions;
    for (const Fixture::Root& r : f.roots) {
        roots.push_back(Object{{"name", r.name}, {"contract", r.contract}, {"version", r.version}, {"type", value_of(r.type)}, {"value", r.value},
            {"commit", optional_text(r.commit)}, {"collection", r.collection}});
    }
    for (const Fixture::Action& a : f.actions) {
        actions.push_back(Object{{"id", a.spec.id}, {"contract", a.spec.contract}, {"version", a.version}, {"params", value_of(a.spec.params)}, {"result", value_of(a.spec.result)},
            {"reentrancy", kPolicies[static_cast<std::size_t>(a.spec.reentrancy)]}, {"cancellable", a.spec.cancellable}, {"answer", a.result.value_or(Value())},
            {"error", a.error ? Value(*a.error) : Value()}, {"pending", a.pending}, {"commits", optional_text(a.commits)}});
    }
    return Object{{"roots", std::move(roots)}, {"actions", std::move(actions)}};
}

}  // namespace

void add_check_ops(Ops& ops) {
    ops["host_check"] = [](const Args& a) -> Value {  // requirements, profile
        RecordReader r(&a.at(1), {}, nullptr);
        return value_of(check_host(requirements_from(a.at(0)), read_profile(r)));
    };
    ops["fixture_read"] = [](const Args& a) -> Value {  // fixture, requirements -> {value, diagnostics}
        Findings d;
        const Fixture f = read_fixture(a.at(0), requirements_from(a.at(1)), {}, d);
        return Object{{"value", fixture_value(f)}, {"diagnostics", value_of(d)}};
    };
    ops["fixture_compatibility"] = [](const Args& a) -> Value {  // fixture, requirements, host
        Findings d;
        RecordReader host(&a.at(2), {}, nullptr);
        return text_list(compatibility(read_fixture(a.at(0), requirements_from(a.at(1)), {}, d), read_host(host)));
    };
    ops["references"] = [](const Args& a) -> Value {  // archive -> [{kind, where, targetKey}]
        Array out;
        for (const Reference& r : references(archive_from(a.at(0)))) out.push_back(Object{{"kind", name(r.kind)}, {"where", r.where}, {"targetKey", r.target}});
        return out;
    };
    ops["unresolved_references"] = [](const Args& a) -> Value {  // archive, element keys -> [{severity, code, element, message}]
        std::set<std::string> keys;
        if (const Array* all = a.at(1).array()) for (const Value& k : *all) if (k.string() != nullptr) keys.insert(*k.string());
        Array out;
        for (const Diagnostic& d : unresolved(archive_from(a.at(0)), [&](const std::string& key) { return keys.contains(key); })) {
            out.push_back(Object{{"severity", kSeverities[static_cast<std::size_t>(d.severity)]}, {"code", d.code}, {"element", d.element}, {"message", d.message}});
        }
        return out;
    };
    ops["rename_impact"] = [](const Args& a) -> Value {  // archive, node, new name
        const RenameImpact impact = rename_impact(archive_from(a.at(0)), a.text(1), a.text(2));
        Object sheets;
        for (const auto& [id, sheet] : impact.sheets) sheets.emplace_back(id, write_sheet(sheet, Form::kFull));
        return Object{{"oldName", optional_text(impact.old_name)}, {"newName", a.at(2)}, {"rewrittenSheets", std::move(sheets)}, {"ruleChanges", text_list(impact.rules)},
            {"scriptMentions", text_list(impact.script_mentions)}};
    };
    ops["script_check"] = [](const Args& a) -> Value {  // source, chunk
        Array out;
        for (const ScriptDiagnostic& d : check_script(a.text(0), a.text(1))) {
            out.push_back(Object{{"severity", kSeverities[static_cast<std::size_t>(d.severity)]}, {"code", name(d.code)}, {"chunk", d.chunk}, {"line", d.line}, {"message", d.message}});
        }
        return out;
    };
    ops["script_api"] = [](const Args&) -> Value {  // {version, members: [{owner, name, params, returns, doc, field}]}
        Array members;
        for (const ApiMember& m : script_api()) members.push_back(Object{{"owner", m.owner}, {"name", m.name}, {"params", m.params}, {"returns", m.returns}, {"doc", m.doc}, {"field", m.field}});
        return Object{{"version", kUiApi}, {"members", std::move(members)}};
    };
}

}  // namespace mason::ui::author
