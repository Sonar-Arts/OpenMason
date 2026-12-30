// A script as JSON: {"version": 1, "ops": [{"op": "create_part", "shape": "cube", "name": "body", ...}, ...]}. This is the format that stays; languages come
// and go. A batch is checked as a whole before any op runs.
//
// "faces" are numbers, {"facing": "+y"}, or {"ref": "x"}: what an earlier op with "as": "x" made.
#pragma once

#include "script/commands.hpp"

namespace mason::editor::script {

inline constexpr int kBatchVersion = 1;

struct BadBatch : std::runtime_error {
    BadBatch(int index, const std::string& message, std::string what_to_do = {}) : std::runtime_error(message), op(index), hint(std::move(what_to_do)) {}
    int op;  // which one; -1: the batch itself
    std::string hint;
};

// Both throw BadBatch.
Value read_batch(std::string_view json);  // the object above, checked
void run_batch(const Value& batch, Commands& on);

// ---- One op, for a language that calls them
using Refs = std::map<std::string, std::pair<Text, Ints>>;  // the part, and faces of it
struct Op {
    const char* name;
    void (*check)(const Value& op);  // what can be said without a model. Throws std::invalid_argument
    std::optional<Ints> (*run)(Commands& on, const Value& op, const Refs& refs);  // the faces it made, for an op that makes some
};
const Op* find_op(std::string_view name);
std::string op_names();  // "create_part, duplicate_part, ..."
NoiseWish noise_of(const Value& op);

}  // namespace mason::editor::script
