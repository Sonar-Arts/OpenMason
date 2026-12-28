#include "contracts.hpp"

#include "validate.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::ui::author {

namespace {

constexpr std::string_view kUndeclared = "fixture:";  // the namespace of what no document declares

bool is_action_id(std::string_view s) {  // "ns:dotted.name"
    bool local = false, piece = false;
    for (const char c : s) {
        if (c == (local ? '.' : ':')) {
            if (!piece) return false;
            local = true;
            piece = false;
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
            piece = true;
        } else {
            return false;
        }
    }
    return local && piece;
}

DataType object_type() {  // without fields
    DataType t;
    t.kind = ValueType::kObject;
    t.nullable = false;
    return t;
}

bool is_root_name(std::string_view s) { return is_data_path(s) && s.find_first_of(".[") == std::string_view::npos; }

std::string ascii_lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

const Object& fields_of(const Value* v) {
    static const Object kNone;
    return v == nullptr || v->object() == nullptr ? kNone : *v->object();
}

const std::string* text_of(const Value& v, std::string_view key) {
    const Value* f = v.field(key);
    return f == nullptr ? nullptr : f->string();
}

Versions versions_in(RecordReader& r, std::string_view key) {
    Versions out;
    if (auto all = r.record(key)) for (const Field& f : fields_of(r.raw(key))) out.emplace(f.first, all->required_int(f.first, 1, kMaxVersion));
    return out;
}

// Calls fn(name, reader) for each record of the object at `key`.
template <typename Fn>
void each_record(RecordReader& r, std::string_view key, Fn&& fn) {
    if (auto all = r.record(key)) for (const Field& f : fields_of(r.raw(key))) if (auto one = all->record(f.first)) fn(f.first, *one);
}

DataType type_in(RecordReader& r, std::string_view key) {
    const Value* v = r.raw(key);
    if (v == nullptr) return r.missing(key), DataType();
    try {
        return DataType::read(*v);
    } catch (const std::invalid_argument& e) {
        return r.error("INVALID_VALUE", key, e.what()), DataType();
    }
}

}  // namespace

// --- Hosts ------------------------------------------------------------------------------------------------

HostProfile read_profile(RecordReader& r) {
    HostProfile p;
    p.ui_api = r.required_int("uiApi", 0, kMaxVersion);
    p.layout_semantics = r.texts("layoutSemantics");
    p.host_apis = versions_in(r, "hostApis");
    p.providers = versions_in(r, "providers");
    return p;
}

Host read_host(RecordReader& r) {
    Host h{read_profile(r), {}, {}};
    each_record(r, "roots", [&](const std::string& name, RecordReader& root) {
        if (!is_root_name(name)) root.error("INVALID_ID", {}, "data root must be an identifier: " + name);
        h.roots.emplace(name, Host::Root{root.required_text("contract"), type_in(root, "type"), root.text("commit")});
    });
    each_record(r, "actions", [&](const std::string& id, RecordReader& action) {
        if (!is_action_id(id)) action.error("INVALID_ID", {}, "action id must be ns:dotted.name: " + id);
        static constexpr std::string_view kReentrancy[] = {"reject", "cancel", "parallel"};
        const std::string word = action.optional_text("reentrancy").value_or("reject");
        const auto at = std::ranges::find(kReentrancy, word);
        if (at == std::end(kReentrancy)) action.error("UNKNOWN_ENUM", "reentrancy", "'" + word + "' is not one of " + bracketed(kReentrancy));
        h.actions.emplace(id, ActionSpec{id, action.required_text("contract"), action.optional_int("since", 1, 1, kMaxVersion), type_in(action, "params"), type_in(action, "result"),
            at == std::end(kReentrancy) ? ActionSpec::Reentrancy::kReject : static_cast<ActionSpec::Reentrancy>(at - kReentrancy), action.flag("cancellable", false)});
    });
    return h;
}

Findings check_host(const Requirements& needed, const HostProfile& host) {
    Findings d;
    check_features(needed.features, d);
    if (needed.ui_api > host.ui_api) {
        d.error("UNSUPPORTED_UI_API", kManifest, "/uiApi", "Document targets ui API " + std::to_string(needed.ui_api) + "; host implements " + std::to_string(host.ui_api));
    }
    if (std::ranges::find(host.layout_semantics, needed.layout_semantics) == host.layout_semantics.end()) {
        d.error("UNSUPPORTED_LAYOUT_SEMANTICS", kManifest, "/layoutSemantics", "Host cannot lay out '" + needed.layout_semantics + "'");
    }
    const auto contracts = [&](const std::vector<HostRequirement>& all, const Versions& offered, std::string_view pointer, const std::string& what) {
        for (const HostRequirement& h : all) {
            const auto have = offered.find(h.id);
            if (have != offered.end() && have->second >= h.version) continue;
            const std::string message = "Requires " + what + " " + h.id + " v" + std::to_string(h.version)
                + (have == offered.end() ? "; host lacks it" : "; host has v" + std::to_string(have->second));
            if (h.optional) d.warning("UNSUPPORTED_HOST_API", kManifest, pointer, message + " (optional, degraded)");
            else d.error("UNSUPPORTED_HOST_API", kManifest, pointer, message);
        }
    };
    contracts(needed.host_apis, host.host_apis, "/hostApis", "host API");
    contracts(needed.providers, host.providers, "/providers", "provider");
    return d;
}

DataType infer(const Value& v) {
    DataType t;
    if (v.is_null()) return t;
    t.nullable = false;
    t.kind = v.boolean() != nullptr ? ValueType::kBool : v.number() != nullptr ? ValueType::kNumber : v.string() != nullptr ? ValueType::kString
        : v.array() != nullptr ? ValueType::kList : ValueType::kObject;
    if (v.array() != nullptr) t.members.push_back({});
    for (const Field& f : fields_of(&v)) {
        t.names.push_back(f.first);
        t.members.push_back(infer(f.second));
        t.members.back().nullable = true;
    }
    return t;
}

Value value_of(const DataType& t) {
    if (t.kind == ValueType::kList) return Object{{"item", value_of(t.members[0])}, {"identity", t.identity.empty() ? Value() : Value(t.identity)}, {"nullable", t.nullable}};
    if (t.kind != ValueType::kObject) return t.describe();
    Object types;
    for (std::size_t i = 0; i < t.names.size(); i++) types.emplace_back(t.names[i], value_of(t.members[i]));
    return Object{{"fields", std::move(types)}, {"nullable", t.nullable}};
}

// --- Fixtures ---------------------------------------------------------------------------------------------

std::string declared_contract(std::string_view root, const Versions& declared) {
    const std::string suffix = "." + std::string(root);
    const std::string *exact = nullptr, *ending = nullptr;
    const auto pick = [](const std::string*& best, const std::string& id) { if (best == nullptr || id.size() < best->size()) best = &id; };  // sorted: the first of a length stays
    for (const auto& [id, version] : declared) {
        const std::string_view local = std::string_view(id).substr(id.find(':') + 1);
        if (local == root) pick(exact, id);
        else if (local.ends_with(suffix)) pick(ending, id);
    }
    return exact != nullptr ? *exact : ending != nullptr ? *ending : std::string();
}

namespace {

class FixtureReader {
public:
    FixtureReader(const Requirements& declared, std::string_view entry, Findings& findings) : entry_(entry), findings_(findings) {
        for (const HostRequirement& h : declared.host_apis) {
            if (!check_contract(h.id, kManifest, "/hostApis")) continue;
            if (h.version < 1) findings.error("INVALID_VALUE", kManifest, "/hostApis", "contract version must be >= 1");
            int& version = versions_[h.id];
            version = std::max(version, h.version);
        }
    }

    Fixture read(const Value& fixture) {
        contracts_ = fixture.field("contracts");
        const Object &data = fields_of(fixture.field("data")), &editable = fields_of(fixture.field("editable"));
        for (const Field& f : data) add_data(f, editable, "/data");
        for (const Field& f : fields_of(&fixture)) {
            static constexpr std::string_view kSections[] = {"data", "collections", "contracts", "editable", "actions"};
            if (std::ranges::find(kSections, f.first) == std::end(kSections) && std::ranges::find(data, f.first, &Field::first) == data.end()) add_data(f, editable, "");
        }
        for (const auto& [name, spec] : fields_of(fixture.field("collections"))) add_collection(name, spec);
        for (const auto& [id, spec] : fields_of(fixture.field("actions"))) add_action(id, spec);
        return std::move(out_);
    }

private:
    void error(std::string_view code, const std::string& pointer, std::string message) { findings_.error(code, entry_, pointer, std::move(message)); }

    bool check_contract(const std::string& id, std::string_view entry, std::string_view pointer) {
        const std::size_t colon = id.find(':');
        if (colon != 0 && colon != std::string::npos) return true;
        findings_.error("INVALID_ID", entry, pointer, "contract id must be namespaced (ns:name): " + id);
        return false;
    }

    int version_of(const std::string& contract) const {
        const auto it = versions_.find(contract);
        return it == versions_.end() ? 1 : it->second;
    }

    void add_data(const Field& f, const Object& editable, std::string_view section) {
        const auto edit = std::ranges::find(editable, f.first, &Field::first);
        const std::string* commit = edit == editable.end() ? nullptr : text_of(edit->second, "commit");
        if (!add_root({f.first, {}, 1, infer(f.second), f.second, commit == nullptr ? std::string() : *commit}, std::string(section) + "/" + pointer_escaped(f.first)) || commit == nullptr) return;
        Fixture::Action a;
        a.spec.id = *commit;
        a.spec.contract = out_.roots.back().contract;
        a.spec.params = object_type();
        a.spec.params.names.push_back("value");
        a.spec.params.members.push_back({});
        a.version = out_.roots.back().version;
        a.commits = f.first;
        add_action(std::move(a), "/editable/" + pointer_escaped(f.first));
    }

    void add_collection(const std::string& name, const Value& spec) {
        const std::string* identity = text_of(spec, "identity");
        const Value* items = spec.field("items");
        Fixture::Root root{name, {}, 1, infer(Array()), items == nullptr || items->array() == nullptr ? Value(Array()) : *items};
        root.type.identity = identity == nullptr ? "id" : *identity;
        root.collection = true;
        const std::string pointer = "/collections/" + pointer_escaped(name);
        if (root.type.identity.empty()) return error("INVALID_VALUE", pointer + "/identity", "a collection needs an identity field");
        if (std::string p = root.type.problem(root.value); !p.empty()) return error("INVALID_VALUE", pointer + "/items", "collection of type " + root.type.describe() + ": " + p);
        add_root(std::move(root), pointer);
    }

    bool add_root(Fixture::Root root, const std::string& pointer) {
        const std::string* named = contracts_ == nullptr ? nullptr : text_of(*contracts_, root.name);
        root.contract = named != nullptr ? *named : declared_contract(root.name, versions_);
        if (named == nullptr && root.contract.empty()) root.contract = std::string(kUndeclared) + ascii_lower(root.name);
        root.version = version_of(root.contract);
        if (!check_contract(root.contract, entry_, "/contracts/" + pointer_escaped(root.name))) return false;
        if (!is_root_name(root.name)) return error("INVALID_ID", pointer, "data root must be an identifier: " + root.name), false;
        if (std::ranges::find(out_.roots, root.name, &Fixture::Root::name) != out_.roots.end()) return error("DUPLICATE_ID", pointer, "data root " + root.name + " is already registered"), false;
        out_.roots.push_back(std::move(root));
        return true;
    }

    void add_action(const std::string& id, const Value& spec) {
        const std::string pointer = "/actions/" + pointer_escaped(id);
        Fixture::Action a;
        a.spec.id = id;
        a.spec.cancellable = true;
        if (const std::string* contract = text_of(spec, "contract")) a.spec.contract = *contract;
        else a.spec.contract = contract_of_action(id);
        a.version = version_of(a.spec.contract);
        if (!check_contract(a.spec.contract, entry_, pointer + "/contract")) return;
        a.spec.params = object_type();
        for (const auto& [name, type] : fields_of(spec.field("params"))) {
            if (type.string() == nullptr) continue;
            const auto kind = from_word<ValueType>(*type.string());
            DataType t;  // a list or an object says nothing of what is in it: anything goes
            if (kind && kind != ValueType::kList && kind != ValueType::kObject) {
                t.kind = kind;
                t.nullable = false;
            }
            a.spec.params.names.push_back(name);
            a.spec.params.members.push_back(std::move(t));
        }
        if (const Value* result = spec.field("result")) {
            a.result = *result;
            a.spec.result = infer(*result);
        }
        const Value* pending = spec.field("pending");
        a.pending = pending != nullptr && pending->is_true();
        if (const std::string* why = text_of(spec, "error")) a.error = *why;
        if (const std::string* policy = text_of(spec, "reentrancy")) {
            static constexpr std::string_view kPolicies[] = {"reject-while-pending", "cancel-previous", "parallel"};
            std::string word = ascii_lower(*policy);
            std::ranges::replace(word, '_', '-');
            const auto at = std::ranges::find(kPolicies, word);
            if (at == std::end(kPolicies)) return error("UNKNOWN_ENUM", pointer + "/reentrancy", "'" + *policy + "' is not one of " + bracketed(kPolicies));
            a.spec.reentrancy = static_cast<ActionSpec::Reentrancy>(at - kPolicies);
        }
        add_action(std::move(a), pointer);
    }

    void add_action(Fixture::Action a, const std::string& pointer) {
        if (!is_action_id(a.spec.id)) return error("INVALID_ID", pointer, "action id must be ns:dotted.name: " + a.spec.id);
        const auto same = [&](const Fixture::Action& other) { return other.spec.id == a.spec.id; };
        if (std::ranges::any_of(out_.actions, same)) return error("DUPLICATE_ID", pointer, "action " + a.spec.id + " is already registered");
        out_.actions.push_back(std::move(a));
    }

    // The longest declared contract the id extends.
    std::string contract_of_action(std::string_view id) const {
        std::string best;
        for (const auto& [contract, version] : versions_) {
            if (contract.size() > best.size() && (id == contract || id.starts_with(contract + "."))) best = contract;
        }
        return best.empty() ? std::string(kUndeclared) + "actions" : best;
    }

    const std::string_view entry_;
    Findings& findings_;
    Versions versions_;  // that the document declares
    const Value* contracts_ = nullptr;
    Fixture out_;
};

// As DataType::problem, but members that are left out are fine.
std::string conforms(const DataType& type, const Value& v, const std::string& at) {
    if (type.kind == ValueType::kObject && v.object() != nullptr) {
        for (const auto& [name, value] : *v.object()) {
            const DataType* t = type.child({name, -1});
            const std::string here = at + "." + name;
            if (t == nullptr) return here + " is not a field of " + type.describe();
            if (std::string p = conforms(*t, value, here); !p.empty()) return p;
        }
        return {};
    }
    if (type.kind == ValueType::kList && v.array() != nullptr) {
        for (std::size_t i = 0; i < v.array()->size(); i++) {
            if (std::string p = conforms(type.members[0], (*v.array())[i], at + "[" + std::to_string(i) + "]"); !p.empty()) return p;
        }
        return {};
    }
    return type.problem(v, at);
}

bool same_type(DataType a, DataType b) {
    a.nullable = b.nullable = true;
    return a.describe() == b.describe();
}

}  // namespace

Fixture read_fixture(const Value& v, const Requirements& declared, std::string_view entry, Findings& findings) {
    return FixtureReader(declared, entry, findings).read(v);
}

std::vector<std::string> compatibility(const Fixture& fixture, const Host& reference) {
    std::vector<std::string> out;
    for (const Fixture::Root& mine : fixture.roots) {
        const std::string what = (mine.collection ? "collection '" : "data root '") + mine.name + "': ";
        const auto it = reference.roots.find(mine.name);
        if (it == reference.roots.end()) {
            out.push_back(what + "the host has none");
            continue;
        }
        const Host::Root& host = it->second;
        if (!mine.contract.starts_with(kUndeclared) && mine.contract != host.contract) {
            out.push_back("data root '" + mine.name + "': contract " + mine.contract + " in the fixture, " + host.contract + " on the host");
        }
        if (mine.collection) {
            if (host.type.kind != ValueType::kList) {
                out.push_back(what + "the host's root is " + host.type.describe());
                continue;
            }
            const Array& items = *mine.value.array();
            for (std::size_t i = 0; i < items.size(); i++) {
                if (const std::string p = conforms(host.type.members[0], items[i], mine.name + "[" + std::to_string(i) + "]"); !p.empty()) out.push_back(what + p);
            }
            continue;
        }
        if (const std::string p = conforms(host.type, mine.value, mine.name); !p.empty()) out.push_back(what + p);
        const auto access = [](const std::string& commit) { return std::string(commit.empty() ? "read-only" : "editable"); };
        if (mine.commit.empty() != host.commit.empty()) out.push_back(what + access(host.commit) + " on the host, " + access(mine.commit) + " in the fixture");
    }
    for (const Fixture::Action& mine : fixture.actions) {
        const std::string what = "action " + mine.spec.id + ": ";
        const auto it = reference.actions.find(mine.spec.id);
        if (it == reference.actions.end()) {
            out.push_back(what + "the host has none");
            continue;
        }
        const ActionSpec& host = it->second;
        if (host.contract != mine.spec.contract) out.push_back(what + "contract " + mine.spec.contract + " in the fixture, " + host.contract + " on the host");
        const DataType &params = mine.spec.params, &wanted = host.params;
        for (std::size_t i = 0; i < params.names.size(); i++) {
            const DataType *type = &params.members[i], *there = wanted.child({params.names[i], -1});
            const std::string name = "parameter '" + params.names[i] + "' is ";
            if (there == nullptr) out.push_back(what + name + "not declared by the host");
            else if (type->kind && !same_type(*type, *there)) out.push_back(what + name + type->describe() + " in the fixture, " + there->describe() + " on the host");
        }
        // Every real call would fail in the preview.
        for (const std::string& name : wanted.names) {
            if (params.child({name, -1}) == nullptr) out.push_back(what + "parameter '" + name + "' is declared by the host but missing from the fixture");
        }
        if (mine.result) if (const std::string p = host.result.problem(*mine.result); !p.empty()) out.push_back(what + "fixture result " + p);
    }
    return out;
}

}  // namespace mason::ui::author
