// A host as data (docs/ui-program/ui-data-binding.md): what it offers its documents, and the fixture an editor runs a
// document on in its place. Both are JSON files, so that a game's plugin can supply them.
#pragma once

#include "archive.hpp"
#include "data.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui::author {

using Versions = std::map<std::string, int, std::less<>>;  // contract or provider id -> newest version

// --- Hosts ------------------------------------------------------------------------------------------------

struct HostProfile {
    int ui_api = 1;
    std::vector<std::string> layout_semantics;
    Versions host_apis, providers;
};
// {uiApi, layoutSemantics: [id], hostApis: {id: version}, providers: {id: version}}
HostProfile read_profile(RecordReader& r);
// An error means that the host has to refuse the document.
Findings check_host(const Requirements& needed, const HostProfile& host);

// A profile and what is behind its contracts: {..., roots: {name: {contract, type, commit?}}, actions: {id: {contract,
// since, params, result, reentrancy: "reject" | "cancel" | "parallel", cancellable}}}, types as DataType::read has them.
struct Host : HostProfile {
    struct Root {
        std::string contract;
        DataType type;
        std::string commit;  // the action that applies edits; empty: read-only
    };
    Parts<Root> roots;
    Parts<ActionSpec> actions;
};
Host read_host(RecordReader& r);

DataType infer(const Value& v);  // the type of a literal, as far as it shows; an object's fields may be null
Value value_of(const DataType& t);

// --- Fixtures ---------------------------------------------------------------------------------------------

// Data and answers for one document. Every member of the file may be left out:
//   data: {root: value}, collections: {root: {identity: "id", items}}, contracts: {root: contract id},
//   editable: {root: {commit: action id}},
//   actions: {id: {params: {name: type}, result, error, pending, contract, reentrancy}}
// Any other member is a data root, so that {"session": {"online": true}} is a fixture too.
struct Fixture {
    struct Root {
        std::string name, contract;
        int version = 1;
        DataType type;  // of a collection: a list
        Value value;
        std::string commit = {};  // empty: read-only
        bool collection = false;
    };
    struct Action {
        ActionSpec spec;
        int version = 1;               // of its contract
        std::optional<Value> result = {};
        std::optional<std::string> error = {};  // it fails with this
        bool pending = false;          // it waits until somebody releases it
        std::string commits = {};      // it applies the edits of this root
    };
    std::vector<Root> roots;      // collections last
    std::vector<Action> actions;  // what commits edits first
};
// What is wrong with it is reported against `entry` and left out.
Fixture read_fixture(const Value& v, const Requirements& declared, std::string_view entry, Findings& findings);

// The declared contract that a root without one stands for: its name after the namespace is the root's or ends in
// ".<root>"; the shortest, then the first. Empty: none.
std::string declared_contract(std::string_view root, const Versions& declared);

// Where the fixture says what is not true of the host the document will run on. It may leave fields out.
std::vector<std::string> compatibility(const Fixture& fixture, const Host& reference);

}  // namespace mason::ui::author
