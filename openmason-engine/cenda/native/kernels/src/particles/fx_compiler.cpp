// Graphs to programs (fx_program.hpp).

#include "fx_program.hpp"

#include "fx_math.hpp"

#include "omformat/omo.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <set>
#include <stdexcept>

namespace mason::particles {

using omfx::Op;
using omfx::Stage;
using omfx::ValueType;

namespace {

constexpr const char* kOpNames[MPG_OP_COUNT] = {
    "const", "dt",  "windx", "windy", "windz", "eage",  "random",  "load", "store", "bcast", "add",   "sub",     "mul",   "div",    "min",
    "max",   "neg", "abs",   "sqrt",  "sin",   "cos",   "exp",     "floor", "safeinv", "lerp", "clamp", "curve", "noise", "curl",  "collide",
    "trail", "outrate"};
constexpr const char* kStageNames[omfx::kStages] = {"EMITTER_SPAWN",   "EMITTER_UPDATE", "PARTICLE_SPAWN",
                                                    "PARTICLE_UPDATE", "EVENT",          "RENDER"};
constexpr const char* kGraphOps[omfx::kOps] = {
    "const", "read", "dt",  "wind", "random", "write", "add",  "sub",   "mul",  "div", "min", "max", "neg", "abs",  "sqrt",  "sin",       "cos",
    "exp",   "floor", "lerp", "clamp", "vec3", "x",  "y",    "z",     "dot",  "cross", "length", "normalize", "curve", "noise", "curl", "collide", "trail"};

const char* stage_name(Stage s) { return kStageNames[static_cast<size_t>(s)]; }
const char* type_name(std::optional<ValueType> t) { return !t ? "null" : *t == ValueType::vec3 ? "VEC3" : "FLOAT"; }

[[noreturn]] void refuse(const std::string& why) { throw std::invalid_argument(why); }

struct Builtin {
    ValueType type;
    std::vector<int32_t> columns;
    bool writable;
};

const std::map<std::string, Builtin>& builtins() {
    static const std::map<std::string, Builtin> all = {
        {"position", {ValueType::vec3, {kPx, kPy, kPz}, true}},
        {"velocity", {ValueType::vec3, {kVx, kVy, kVz}, true}},
        {"age", {ValueType::scalar, {kAge}, true}},
        {"lifetime", {ValueType::scalar, {}, false}},
        {"normalizedAge", {ValueType::scalar, {}, false}},
        {"rotation", {ValueType::scalar, {kRot}, true}},
        {"spin", {ValueType::scalar, {kSpin}, true}},
        {"startSize", {ValueType::scalar, {kSize0}, true}},
        {"endSize", {ValueType::scalar, {kSize1}, true}},
    };
    return all;
}

// A node of a stage whose modules have become one list.
struct Node {
    std::string id;
    Op op;
    std::vector<size_t> in;
    std::vector<float> values;
    std::string attribute;
    std::optional<ValueType> type;  // none: a sink
    bool uniform = false;
    bool live = false;
    std::vector<float> constant;  // folded
    int last_use = -1;
    std::vector<int32_t> regs;  // one a component

    [[nodiscard]] int width() const { return omfx::width(*type); }
};

using Names = std::set<std::string>;

struct StageCode {
    Stage kind;
    const omfx::Effect& effect;
    std::vector<Node> nodes;
    bool custom = false;

    [[nodiscard]] bool emitter() const { return kind == Stage::emitter_update; }

    [[noreturn]] void error(const Node& n, const std::string& why) const {
        refuse(effect.name + ": " + stage_name(kind) + " node '" + n.id + "': " + why);
    }

    void infer(const omfx::Graph& graph) {
        for (Node& n : nodes) {
            std::vector<std::optional<ValueType>> t;
            bool all_uniform = true;
            for (const size_t i : n.in) {
                t.push_back(nodes[i].type);
                all_uniform = all_uniform && nodes[i].uniform;
            }
            n.type = type_of(graph, n, t);
            switch (n.op) {
                case Op::constant: case Op::dt: case Op::wind: n.uniform = true; break;
                case Op::random: case Op::read: n.uniform = emitter(); break;
                case Op::write: case Op::collide: case Op::trail: n.uniform = false; break;
                default: n.uniform = all_uniform;
            }
            if (emitter() && (n.op == Op::collide || n.op == Op::trail)) {
                error(n, std::string(kGraphOps[static_cast<size_t>(n.op)]) + " only runs on particles");
            }
        }
    }

    // What reaches a sink lives; a write to an attribute of the graph's own only counts if something reads it.
    void mark_live(const Names& read) {
        for (Node& n : nodes) {
            n.live = false;
            n.last_use = -1;
        }
        for (size_t i = nodes.size(); i-- > 0;) {
            Node& n = nodes[i];
            if (n.op == Op::write) {
                n.live = n.live || emitter() || builtins().contains(n.attribute) || read.contains(n.attribute);
            } else if (n.op == Op::collide || n.op == Op::trail) {
                n.live = true;
            }
            if (!n.live) continue;
            for (const size_t source : n.in) {
                nodes[source].live = true;
                nodes[source].last_use = std::max(nodes[source].last_use, static_cast<int>(i));
            }
        }
    }

    void collect_reads(Names& into) const {
        for (const Node& n : nodes) {
            if (n.live && n.op == Op::read && !builtins().contains(n.attribute)) into.insert(n.attribute);
        }
    }

private:
    using Types = std::vector<std::optional<ValueType>>;

    [[nodiscard]] std::optional<ValueType> type_of(const omfx::Graph& graph, const Node& n, const Types& t) const {
        constexpr auto f = ValueType::scalar, v = ValueType::vec3;
        switch (n.op) {
            case Op::constant: return n.values.size() == 3 ? v : f;
            case Op::read: return attribute_type(graph, n, false);
            case Op::write: {
                const ValueType at = attribute_type(graph, n, true);
                if (t[0] != at) {
                    error(n, std::string("writes a ") + type_name(t[0]) + " to " + type_name(at) + " attribute '" + n.attribute
                                 + "'");
                }
                return std::nullopt;
            }
            case Op::dt: case Op::random: return f;
            case Op::wind: return v;
            case Op::add: case Op::sub: case Op::mul: case Op::div: case Op::min: case Op::max: return broadcast(n, t[0], t[1]);
            case Op::neg: case Op::abs: case Op::sqrt: case Op::sin: case Op::cos: case Op::exp: case Op::floor: return t[0];
            case Op::lerp: case Op::clamp: return broadcast(n, broadcast(n, t[0], t[1]), t[2]);
            case Op::vec3: expect(n, t, {f, f, f}); return v;
            case Op::x: case Op::y: case Op::z: case Op::length: case Op::noise: expect(n, t, {v}); return f;
            case Op::normalize: case Op::curl: expect(n, t, {v}); return v;
            case Op::dot: expect(n, t, {v, v}); return f;
            case Op::cross: expect(n, t, {v, v}); return v;
            case Op::curve: expect(n, t, {f}); return f;
            case Op::collide: expect(n, t, {v}); return std::nullopt;
            case Op::trail: return std::nullopt;
        }
        return std::nullopt;
    }

    [[nodiscard]] ValueType attribute_type(const omfx::Graph& graph, const Node& n, bool write) const {
        if (emitter()) {
            if (n.attribute == "spawnRate") return ValueType::scalar;
            if (n.attribute != "emitterAge") {
                error(n, "EMITTER_UPDATE has spawnRate and emitterAge, not '" + n.attribute + "'");
            }
            if (write) error(n, "emitterAge is read-only");
            return ValueType::scalar;
        }
        if (const auto b = builtins().find(n.attribute); b != builtins().end()) {
            if (write && !b->second.writable) error(n, "'" + n.attribute + "' is read-only");
            return b->second.type;
        }
        for (const omfx::Attribute& a : graph.attributes) {
            if (a.name == n.attribute) return a.type;
        }
        error(n, "unknown attribute '" + n.attribute + "' (declare custom attributes on the graph)");
    }

    [[nodiscard]] std::optional<ValueType> broadcast(const Node& n, std::optional<ValueType> a, std::optional<ValueType> b) const {
        if (a == b || b == ValueType::scalar) return a;
        if (a == ValueType::scalar) return b;
        error(n, std::string("mismatched operand types ") + type_name(a) + " and " + type_name(b));
    }

    void expect(const Node& n, const Types& got, std::initializer_list<ValueType> want) const {
        if (std::equal(got.begin(), got.end(), want.begin(), want.end())) return;
        const auto list = [](const auto& types) {
            std::string out;
            for (const std::optional<ValueType> t : types) out += (out.empty() ? "" : ", ") + std::string(type_name(t));
            return "[" + out + "]";
        };
        error(n, std::string(kGraphOps[static_cast<size_t>(n.op)]) + " takes " + list(want) + ", got " + list(got));
    }
};

// ---- built-in modules as operators ----------------------------------------------------------------

omfx::Node constant(const char* id, std::vector<float> v) { return {id, Op::constant, {}, std::move(v), std::nullopt}; }
omfx::Node read(const char* id, const char* attribute) { return {id, Op::read, {}, {}, attribute}; }
omfx::Node write(const char* attribute, const char* value) { return {"out", Op::write, {value}, {}, attribute}; }
omfx::Node op(const char* id, Op o, std::vector<std::string> in = {}) { return {id, o, std::move(in), {}, std::nullopt}; }

std::vector<omfx::Node> lower(const omfx::Effect& e, Stage kind, const std::string& name, size_t position) {
    const auto in_stage = [&](bool ok) {
        if (!ok) refuse(e.name + ": built-in '" + name + "' is in the wrong stage");
    };
    const bool update = kind == Stage::particle_update;
    if (name == "lifetime" || name == "initialize") {  // the system's own work
        const Stage home = name == "lifetime" ? Stage::particle_update : Stage::particle_spawn;
        if (kind != home || position != 0) {
            refuse(e.name + ": built-in '" + name + "' must come first in " + stage_name(home));
        }
        return {};
    }
    if (name == "forces") {
        in_stage(update);
        // v = (v + (gravity + wind * influence) * dt) * exp(-drag * dt)
        return {constant("g", {e.gravity[0], e.gravity[1], e.gravity[2]}), op("w", Op::wind), constant("wi", {e.wind}),
                op("ww", Op::mul, {"w", "wi"}), op("a", Op::add, {"g", "ww"}), op("dt", Op::dt), op("ad", Op::mul, {"a", "dt"}),
                read("v", "velocity"), op("v2", Op::add, {"v", "ad"}), constant("nd", {-e.drag}), op("x", Op::mul, {"nd", "dt"}),
                op("dm", Op::exp, {"x"}), op("v3", Op::mul, {"v2", "dm"}), write("velocity", "v3")};
    }
    if (name == "move") {
        in_stage(update);
        if (e.collides) return {read("v", "velocity"), op("c", Op::collide, {"v"})};
        return {read("p", "position"), read("v", "velocity"), op("dt", Op::dt), op("d", Op::mul, {"v", "dt"}),
                op("p2", Op::add, {"p", "d"}), write("position", "p2")};
    }
    if (name == "spin") {
        in_stage(update);
        return {read("r", "rotation"), read("s", "spin"), op("dt", Op::dt), op("sd", Op::mul, {"s", "dt"}),
                op("r2", Op::add, {"r", "sd"}), write("rotation", "r2")};
    }
    if (name == "trail") {
        in_stage(update);
        const bool any = std::any_of(e.sub_emitters.begin(), e.sub_emitters.end(),
                                     [](const omfx::SubEmitter& s) { return s.trigger == omfx::Trigger::trail; });
        return any ? std::vector{op("t", Op::trail)} : std::vector<omfx::Node>{};
    }
    if (name == "rate") {
        in_stage(kind == Stage::emitter_update);
        return {constant("r", {e.rate}), write("spawnRate", "r")};
    }
    refuse(e.name + ": unknown built-in module '" + name + "'");
}

StageCode expand(const omfx::Effect& e, const omfx::Graph& graph, Stage kind) {
    std::vector<omfx::Module> stack = omfx::default_stack(kind);
    for (const omfx::StageStack& s : graph.stages) {
        if (s.stage == kind) stack = s.modules;
    }
    StageCode out{kind, e, {}, false};
    Names seen;
    for (size_t m = 0; m < stack.size(); m++) {
        const omfx::Module& module = stack[m];
        if (module.builtin && !seen.insert(*module.builtin).second) {
            refuse(e.name + ": built-in '" + *module.builtin + "' listed twice in " + stage_name(kind));
        }
        out.custom = out.custom || !module.builtin;
        std::map<std::string, size_t> local;
        for (const omfx::Node& n : module.builtin ? lower(e, kind, *module.builtin, m) : module.nodes) {
            Node node;
            node.id = module.name + "." + n.id;
            node.op = n.op;
            for (const std::string& input : n.inputs) node.in.push_back(local.at(input));
            node.values = n.values;
            node.attribute = n.attribute.value_or("");
            local[n.id] = out.nodes.size();
            out.nodes.push_back(std::move(node));
        }
    }
    if (kind == Stage::particle_update && !seen.contains("lifetime")) {
        refuse(e.name + ": PARTICLE_UPDATE must start with the built-in 'lifetime'");
    }
    if (kind == Stage::particle_spawn && !seen.contains("initialize")) {
        refuse(e.name + ": PARTICLE_SPAWN must start with the built-in 'initialize'");
    }
    return out;
}

// ---- code -----------------------------------------------------------------------------------------

int32_t math_op(Op o) {
    switch (o) {
        case Op::add: return MPG_OP_ADD;
        case Op::sub: return MPG_OP_SUB;
        case Op::mul: return MPG_OP_MUL;
        case Op::div: return MPG_OP_DIV;
        case Op::min: return MPG_OP_MIN;
        case Op::max: return MPG_OP_MAX;
        case Op::neg: return MPG_OP_NEG;
        case Op::abs: return MPG_OP_ABS;
        case Op::sqrt: return MPG_OP_SQRT;
        case Op::sin: return MPG_OP_SIN;
        case Op::cos: return MPG_OP_COS;
        case Op::exp: return MPG_OP_EXP;
        case Op::floor: return MPG_OP_FLOOR;
        case Op::lerp: return MPG_OP_LERP;
        case Op::clamp: return MPG_OP_CLAMP;
        default: return -1;
    }
}

using CustomColumns = std::map<std::string, std::vector<int32_t>>;

class Generator {
public:
    Generator(StageCode& stage, const CustomColumns& columns) : stage_(stage), custom_(columns) {}

    Program run() {
        std::vector<Node>& nodes = stage_.nodes;
        for (size_t i = 0; i < nodes.size(); i++) {
            Node& n = nodes[i];
            if (!n.live) continue;
            fold(n);
            if (n.uniform) uniform(n); else lane(n);
            for (size_t k = 0; k < n.in.size(); k++) {
                Node& s = nodes[n.in[k]];
                // An input given twice is let go once.
                if (std::find(n.in.begin(), n.in.begin() + static_cast<std::ptrdiff_t>(k), n.in[k])
                    != n.in.begin() + static_cast<std::ptrdiff_t>(k)) continue;
                if (s.last_use != static_cast<int>(i) || s.uniform) continue;
                for (const int32_t r : s.regs) release(r);
            }
        }
        for (const int32_t column : dirty_) emit(out_.lane_code, {MPG_OP_STORE, column, cache_.at(column)});
        if (stage_.emitter() && rate_written_) emit(out_.uniform_code, {MPG_OP_OUTRATE, rate_});
        out_.stage = stage_.kind;
        out_.uniform_registers = std::max(1, uniforms_);
        out_.lane_registers = static_cast<int32_t>(holders_.size());
        return std::move(out_);
    }

private:
    using Code = std::vector<int32_t>;

    static void emit(Code& code, std::initializer_list<int32_t> words) { code.insert(code.end(), words); }

    // ---- constants ----

    void fold(Node& n) const {
        switch (n.op) {
            case Op::constant: n.constant = n.values; return;
            case Op::read: case Op::write: case Op::dt: case Op::wind: case Op::random: case Op::collide: case Op::trail: return;
            default: break;
        }
        std::vector<const std::vector<float>*> args;
        for (const size_t i : n.in) {
            args.push_back(&stage_.nodes[i].constant);
            if (args.back()->empty()) return;
        }
        n.constant = evaluate(n, args);
    }

    // The very operations the generated instructions do.
    static std::vector<float> evaluate(const Node& n, const std::vector<const std::vector<float>*>& args) {
        const auto w = static_cast<size_t>(n.width());
        const auto at = [&](size_t arg, size_t c) { return args[arg]->size() == 1 ? (*args[arg])[0] : (*args[arg])[c]; };
        const auto dot = [&](size_t a, size_t b) { return at(a, 0) * at(b, 0) + at(a, 1) * at(b, 1) + at(a, 2) * at(b, 2); };
        std::vector<float> out(w);
        switch (n.op) {
            case Op::vec3: return {at(0, 0), at(1, 0), at(2, 0)};
            case Op::x: return {at(0, 0)};
            case Op::y: return {at(0, 1)};
            case Op::z: return {at(0, 2)};
            case Op::dot: return {dot(0, 1)};
            case Op::length: return {unary(MPG_OP_SQRT, dot(0, 0))};
            case Op::normalize: {
                const float inverse = unary(MPG_OP_SAFEINV, unary(MPG_OP_SQRT, dot(0, 0)));
                return {at(0, 0) * inverse, at(0, 1) * inverse, at(0, 2) * inverse};
            }
            case Op::cross:
                return {at(0, 1) * at(1, 2) - at(0, 2) * at(1, 1), at(0, 2) * at(1, 0) - at(0, 0) * at(1, 2),
                        at(0, 0) * at(1, 1) - at(0, 1) * at(1, 0)};
            case Op::curve: return {curve(n.values, at(0, 0))};
            case Op::noise: return {noise(at(0, 0), at(0, 1), at(0, 2))};
            case Op::curl: curl(at(0, 0), at(0, 1), at(0, 2), out[0], out[1], out[2]); return out;
            default: break;
        }
        for (size_t c = 0; c < w; c++) {
            if (n.op == Op::lerp) out[c] = at(0, c) + (at(1, c) - at(0, c)) * at(2, c);
            else if (n.op == Op::clamp) out[c] = min_of(max_of(at(0, c), at(1, c)), at(2, c));
            else if (args.size() == 2) out[c] = binary(math_op(n.op), at(0, c), at(1, c));
            else out[c] = unary(math_op(n.op), at(0, c));
        }
        return out;
    }

    int32_t constant_register(float v) {
        const auto [at, fresh] = constants_.try_emplace(std::bit_cast<uint32_t>(v), uniforms_);
        if (fresh) {
            emit(out_.uniform_code, {MPG_OP_CONST, uniforms_++, static_cast<int32_t>(out_.constants.size())});
            out_.constants.push_back(v);
        }
        return at->second;
    }

    // ---- once a run ----

    void uniform(Node& n) {
        if (!n.constant.empty()) {
            for (const float v : n.constant) n.regs.push_back(constant_register(v));
            return;
        }
        switch (n.op) {
            case Op::dt:
                if (dt_ < 0) dt_ = single(MPG_OP_DT);
                n.regs = {dt_};
                break;
            case Op::wind:
                if (wind_.empty()) {
                    for (const int32_t o : {MPG_OP_WINDX, MPG_OP_WINDY, MPG_OP_WINDZ}) wind_.push_back(single(o));
                }
                n.regs = wind_;
                break;
            case Op::random: n.regs = {single(MPG_OP_RANDOM)}; break;
            case Op::read:
                if (n.attribute == "emitterAge") {
                    if (age_ < 0) age_ = single(MPG_OP_EAGE);
                    n.regs = {age_};
                } else {
                    if (rate_ < 0) rate_ = constant_register(stage_.effect.rate);
                    n.regs = {rate_};
                }
                break;
            default: n.regs = math(n, out_.uniform_code);
        }
    }

    int32_t single(int32_t opcode) {
        emit(out_.uniform_code, {opcode, uniforms_});
        return uniforms_++;
    }

    // ---- over the particles ----

    void lane(Node& n) {
        if (stage_.emitter()) {  // only the write is not uniform
            rate_ = stage_.nodes[n.in[0]].regs[0];
            rate_written_ = true;
            return;
        }
        switch (n.op) {
            case Op::random:
                n.regs = {alloc()};
                emit(out_.lane_code, {MPG_OP_RANDOM, n.regs[0]});
                break;
            case Op::read: n.regs = read_attribute(n.attribute); break;
            case Op::write: write_attribute(n.attribute, stage_.nodes[n.in[0]]); break;
            case Op::collide: {
                const Node& v = stage_.nodes[n.in[0]];
                const int32_t x = operand(v, 0), y = operand(v, 1), z = operand(v, 2);
                flush({kPx, kPy, kPz, kAge, kSize0, kSize1});
                emit(out_.lane_code, {MPG_OP_COLLIDE, x, y, z});
                // It wrote position and velocity itself.
                for (const int32_t column : {kPx, kPy, kPz, kVx, kVy, kVz}) forget(column);
                break;
            }
            case Op::trail:
                flush({kPx, kPy, kPz, kVx, kVy, kVz});
                emit(out_.lane_code, {MPG_OP_TRAIL});
                break;
            default: n.regs = math(n, out_.lane_code);
        }
    }

    [[nodiscard]] const std::vector<int32_t>& columns(const std::string& attribute) const {
        const auto b = builtins().find(attribute);
        return b != builtins().end() ? b->second.columns : custom_.at(attribute);
    }

    std::vector<int32_t> read_attribute(const std::string& attribute) {
        if (attribute == "normalizedAge") {
            const int32_t age = column(kAge), inverse = column(kInvLife), r = alloc();
            emit(out_.lane_code, {MPG_OP_MUL, r, age, inverse});
            return {r};
        }
        if (attribute == "lifetime") {
            const int32_t one = broadcast(constant_register(1.F)), inverse = column(kInvLife), r = alloc();
            emit(out_.lane_code, {MPG_OP_DIV, r, one, inverse});
            return {r};
        }
        std::vector<int32_t> regs;
        for (const int32_t c : columns(attribute)) {
            regs.push_back(column(c));
            hold(regs.back());
        }
        return regs;
    }

    // The register a column is in: loaded once, passed on from then.
    int32_t column(int32_t c) {
        if (const auto at = cache_.find(c); at != cache_.end()) return at->second;
        const int32_t r = alloc();
        emit(out_.lane_code, {MPG_OP_LOAD, r, c});
        cache_[c] = r;
        return r;
    }

    void write_attribute(const std::string& attribute, const Node& value) {
        const std::vector<int32_t>& to = columns(attribute);
        for (size_t c = 0; c < to.size(); c++) {
            const int32_t r = operand(value, c);
            hold(r);
            if (const auto old = cache_.find(to[c]); old != cache_.end()) release(old->second);
            cache_[to[c]] = r;
            dirty_.insert(to[c]);
        }
    }

    void flush(std::initializer_list<int32_t> which) {
        for (const int32_t c : which) {
            if (dirty_.erase(c) > 0) emit(out_.lane_code, {MPG_OP_STORE, c, cache_.at(c)});
        }
    }

    void forget(int32_t c) {
        dirty_.erase(c);
        if (const auto at = cache_.find(c); at != cache_.end()) {
            const int32_t r = at->second;
            cache_.erase(at);
            release(r);
        }
    }

    int32_t broadcast(int32_t uniform_register) {
        const auto at = broadcasts_.find(uniform_register);
        if (at != broadcasts_.end()) return at->second;
        const int32_t r = alloc();  // for good
        emit(out_.lane_code, {MPG_OP_BCAST, r, uniform_register});
        permanent_.insert(r);
        return broadcasts_[uniform_register] = r;
    }

    // Component c of a value as a lane register.
    int32_t operand(const Node& n, size_t c) {
        const int32_t r = n.regs[n.width() == 1 ? 0 : c];
        return n.uniform ? broadcast(r) : r;
    }

    // ---- arithmetic, in either code ----

    std::vector<int32_t> math(const Node& n, Code& code) {
        const bool once = n.uniform;
        const auto in = [&](size_t arg, size_t c) {
            const Node& s = stage_.nodes[n.in[arg]];
            return once ? s.regs[s.width() == 1 ? 0 : c] : operand(s, c);
        };
        const auto fresh = [&] { return once ? uniforms_++ : alloc(); };
        const auto drop = [&](std::initializer_list<int32_t> regs) {
            if (once) return;
            for (const int32_t r : regs) release(r);
        };
        const auto keep = [&](std::vector<int32_t> regs) {
            if (!once) {
                for (const int32_t r : regs) hold(r);
            }
            return regs;
        };
        // ((ax * bx + ay * by) + az * bz), as evaluate() has it.
        const auto dot = [&](size_t a, size_t b) {
            const int32_t x = fresh(), y = fresh(), s = fresh();
            emit(code, {MPG_OP_MUL, x, in(a, 0), in(b, 0)});
            emit(code, {MPG_OP_MUL, y, in(a, 1), in(b, 1)});
            emit(code, {MPG_OP_ADD, s, x, y});
            drop({x, y});
            const int32_t z = fresh(), d = fresh();
            emit(code, {MPG_OP_MUL, z, in(a, 2), in(b, 2)});
            emit(code, {MPG_OP_ADD, d, s, z});
            drop({s, z});
            return d;
        };
        std::vector<int32_t> out;
        switch (n.op) {
            case Op::vec3: {
                const int32_t x = in(0, 0), y = in(1, 0), z = in(2, 0);
                return keep({x, y, z});
            }
            case Op::x: return keep({in(0, 0)});
            case Op::y: return keep({in(0, 1)});
            case Op::z: return keep({in(0, 2)});
            case Op::dot: return {dot(0, 1)};
            case Op::length: {
                const int32_t d = dot(0, 0), r = fresh();
                emit(code, {MPG_OP_SQRT, r, d});
                drop({d});
                return {r};
            }
            case Op::normalize: {
                const int32_t d = dot(0, 0), length = fresh();
                emit(code, {MPG_OP_SQRT, length, d});
                const int32_t inverse = fresh();
                emit(code, {MPG_OP_SAFEINV, inverse, length});
                for (size_t c = 0; c < 3; c++) {
                    out.push_back(fresh());
                    emit(code, {MPG_OP_MUL, out.back(), in(0, c), inverse});
                }
                drop({d, length, inverse});
                return out;
            }
            case Op::cross: {
                static constexpr size_t kTerms[3][4] = {{1, 2, 2, 1}, {2, 0, 0, 2}, {0, 1, 1, 0}};
                for (const auto& k : kTerms) {
                    const int32_t p = fresh(), q = fresh();
                    emit(code, {MPG_OP_MUL, p, in(0, k[0]), in(1, k[1])});
                    emit(code, {MPG_OP_MUL, q, in(0, k[2]), in(1, k[3])});
                    out.push_back(fresh());
                    emit(code, {MPG_OP_SUB, out.back(), p, q});
                    drop({p, q});
                }
                return out;
            }
            case Op::curve: {
                out_.curves.push_back(n.values);
                const int32_t r = fresh();
                emit(code, {MPG_OP_CURVE, r, in(0, 0), static_cast<int32_t>(out_.curves.size()) - 1});
                return {r};
            }
            case Op::noise: {
                const int32_t r = fresh();
                const int32_t x = in(0, 0), y = in(0, 1), z = in(0, 2);
                emit(code, {MPG_OP_NOISE, r, x, y, z});
                return {r};
            }
            case Op::curl: {
                const int32_t x = in(0, 0), y = in(0, 1), z = in(0, 2);
                for (int c = 0; c < 3; c++) out.push_back(fresh());
                emit(code, {MPG_OP_CURL, out[0], out[1], out[2], x, y, z});
                return out;
            }
            default: break;
        }
        for (size_t c = 0; c < static_cast<size_t>(n.width()); c++) {
            out.push_back(fresh());
            int32_t args[3] = {};
            for (size_t a = 0; a < n.in.size(); a++) args[a] = in(a, c);
            emit(code, {math_op(n.op), out.back()});
            code.insert(code.end(), args, args + n.in.size());
        }
        return out;
    }

    // ---- lane registers: one is free again when nothing holds it ----

    int32_t alloc() {
        int32_t r = 0;
        if (!free_.empty()) {
            r = free_.back();
            free_.pop_back();
        } else {
            r = static_cast<int32_t>(holders_.size());
            holders_.push_back(0);
        }
        holders_[static_cast<size_t>(r)] = 1;
        return r;
    }
    void hold(int32_t r) { holders_[static_cast<size_t>(r)]++; }
    void release(int32_t r) {
        if (!permanent_.contains(r) && --holders_[static_cast<size_t>(r)] == 0) free_.push_back(r);
    }

    StageCode& stage_;
    const CustomColumns& custom_;
    Program out_;
    std::map<uint32_t, int32_t> constants_;  // by bits: the uniform register
    int32_t uniforms_ = 0;
    std::vector<int32_t> holders_, free_;
    std::map<int32_t, int32_t> broadcasts_;  // uniform register: lane register
    std::set<int32_t> permanent_;
    std::map<int32_t, int32_t> cache_;  // column: the lane register with its value
    std::set<int32_t> dirty_;           // columns whose value is not stored yet
    int32_t dt_ = -1, age_ = -1, rate_ = -1;
    std::vector<int32_t> wind_;
    bool rate_written_ = false;
};

}  // namespace

float unary(int32_t opcode, float a) {
    switch (opcode) {
        case MPG_OP_NEG: return -a;
        case MPG_OP_ABS: return std::fabs(a);
        case MPG_OP_SQRT: return std::sqrt(a);
        case MPG_OP_SIN: return sine(a);
        case MPG_OP_COS: return cosine(a);
        case MPG_OP_EXP: return exponential(a);
        case MPG_OP_FLOOR: return std::floor(a);
        default: return a > 1e-12F ? 1.F / a : 0.F;  // SAFEINV
    }
}

float binary(int32_t opcode, float a, float b) {
    switch (opcode) {
        case MPG_OP_ADD: return a + b;
        case MPG_OP_SUB: return a - b;
        case MPG_OP_MUL: return a * b;
        case MPG_OP_DIV: return a / b;
        case MPG_OP_MIN: return min_of(a, b);
        default: return max_of(a, b);
    }
}

float curve(const std::vector<float>& keys, float t) {
    if (t <= keys[0]) return keys[1];
    for (size_t i = 2; i < keys.size(); i += 2) {
        if (t <= keys[i]) {
            const float span = keys[i] - keys[i - 2], from = keys[i - 1];
            return span <= 0.F ? keys[i + 1] : from + (keys[i + 1] - from) * ((t - keys[i - 2]) / span);
        }
    }
    return keys.back();
}

Programs compile(const omfx::Effect& effect) {
    static const omfx::Graph kDefault;
    const omfx::Graph& graph = effect.graph ? *effect.graph : kDefault;
    for (const omfx::StageStack& s : graph.stages) {
        if (s.modules.empty()) continue;
        if (s.stage == Stage::emitter_spawn || s.stage == Stage::event || s.stage == Stage::render) {
            refuse(effect.name + ": " + stage_name(s.stage) + " modules are not supported by the CPU backend (events run as"
                   " sub-emitters / FX handlers, render settings are effect fields)");
        }
    }
    StageCode spawn = expand(effect, graph, Stage::particle_spawn);
    StageCode update = expand(effect, graph, Stage::particle_update);
    StageCode emitter = expand(effect, graph, Stage::emitter_update);
    for (StageCode* s : {&spawn, &update, &emitter}) s->infer(graph);

    // An attribute lives when a live node reads it, and reading it may make others live.
    Names read;
    for (;;) {
        spawn.mark_live(read);
        update.mark_live(read);
        const size_t before = read.size();
        spawn.collect_reads(read);
        update.collect_reads(read);
        if (read.size() == before) break;
    }
    emitter.mark_live({});

    Programs out;
    CustomColumns columns;
    for (const omfx::Attribute& a : graph.attributes) {
        if (!read.contains(a.name)) continue;
        for (size_t c = 0; c < static_cast<size_t>(omfx::width(a.type)); c++) {
            columns[a.name].push_back(kBuiltinColumns + static_cast<int32_t>(out.custom_names.size()));
            out.custom_names.push_back(a.type == ValueType::scalar ? a.name : a.name + "." + "xyz"[c]);
            out.custom_defaults.push_back(a.initial[c]);
        }
    }
    if (spawn.custom) out.spawn = Generator(spawn, columns).run();
    out.update = Generator(update, columns).run();
    if (emitter.custom) out.emitter = Generator(emitter, columns).run();
    return out;
}

int32_t instruction_count(const std::vector<int32_t>& code) {
    int32_t n = 0;
    for (size_t pc = 0; pc < code.size(); pc += static_cast<size_t>(mpg_op_length(code[pc]))) n++;
    return n;
}

std::string disassemble(const Program& p) {
    std::string out;
    const auto list = [&](const std::vector<int32_t>& code) {
        for (size_t pc = 0; pc < code.size(); pc += static_cast<size_t>(mpg_op_length(code[pc]))) {
            out += std::string("  ") + kOpNames[code[pc]];
            for (size_t k = 1; k < static_cast<size_t>(mpg_op_length(code[pc])); k++) {
                out += (k == 1 ? " " : ", ") + std::to_string(code[pc + k]);
            }
            if (code[pc] == MPG_OP_CONST) {
                out += "  ; " + cenda::omformat::omo::java_float(p.constants[static_cast<size_t>(code[pc + 2])]);
            }
            out += '\n';
        }
    };
    out += std::string("; ") + stage_name(p.stage) + " uniform\n";
    list(p.uniform_code);
    out += "; lanes\n";
    list(p.lane_code);
    return out;
}

}  // namespace mason::particles
