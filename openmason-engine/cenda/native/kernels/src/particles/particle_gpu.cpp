// The Mason particle kernel generator (mason/particle_gpu.h).

#include "mason/particle_gpu.h"

#include "particle_glsl.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

using namespace mason::particles;

thread_local std::string t_error;
thread_local std::string t_source;

constexpr int32_t kLengths[MPG_OP_COUNT] = {3, 2, 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 4, 4, 4,
                                            3, 3, 3, 3, 3, 3, 3, 3, 5, 5, 4, 5, 7, 4, 1, 2};
constexpr const char* kColumns[MPG_COLUMNS] = {"px",       "py",  "pz",   "vx",    "vy",   "vz", "age",
                                               "inv_life", "rot", "spin", "size0", "size1"};

struct Refused : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The shortest decimal that reads back as `v`, without an exponent.
std::string number(float v) {
    if (!std::isfinite(v)) throw Refused("a constant is not finite");
    if (v == 0.0F) return "0.0";
    char text[32];
    for (int digits = 0; digits < 9; digits++) {
        std::snprintf(text, sizeof text, "%.*e", digits, static_cast<double>(std::fabs(v)));
        if (std::strtof(text, nullptr) == std::fabs(v)) break;
    }
    std::string mantissa;
    const char* c = text;
    for (; *c != 'e'; c++) {
        if (*c >= '0' && *c <= '9') mantissa += *c;  // whatever the locale's decimal separator is
    }
    const int point = std::atoi(c + 1) + 1;  // digits before the decimal point
    while (mantissa.size() > 1 && mantissa.back() == '0') mantissa.pop_back();
    const int size = static_cast<int>(mantissa.size());
    std::string out;
    if (point <= 0) {
        out = "0." + std::string(static_cast<size_t>(-point), '0') + mantissa;
    } else if (point >= size) {
        out = mantissa + std::string(static_cast<size_t>(point - size), '0') + ".0";
    } else {
        out = mantissa.substr(0, static_cast<size_t>(point)) + "." + mantissa.substr(static_cast<size_t>(point));
    }
    return v < 0.0F ? "(-" + out + ")" : out;
}

std::string text(const char* s) { return s; }
std::string text(const std::string& s) { return s; }
std::string text(float v) { return number(v); }
std::string text(int32_t v) { return std::to_string(v); }
std::string text(uint32_t v) { return std::to_string(v) + "u"; }

template <class... Parts>
std::string cat(const Parts&... parts) {
    return (text(parts) + ...);
}

struct Vec3 {
    std::string x, y, z;
};

// Which of the shared functions a kernel calls.
enum : unsigned { kUseKey = 1, kUseRandom = 2, kUseNoise = 4, kUseColor = 8, kUseSize = 16, kUseFade = 32 };

class Writer {
public:
    template <class... Parts>
    void line(const Parts&... parts) {
        out_.append(static_cast<size_t>(indent_) * 4, ' ');
        out_ += cat(parts...);
        out_ += '\n';
    }
    // `head {` ... `}`
    template <class... Parts>
    void open(const Parts&... head) {
        line(head..., " {");
        indent_++;
    }
    void otherwise(const std::string& condition = "") {
        indent_--;
        line(condition.empty() ? std::string("} else {") : "} else if (" + condition + ") {");
        indent_++;
    }
    void close(const char* tail = "") {
        indent_--;
        line("}", tail);
    }
    void raw(const std::string& s) { out_ += s; }
    void blank() { out_ += '\n'; }
    std::string take() { return std::move(out_); }

private:
    std::string out_;
    int indent_ = 0;
};

class Generator {
public:
    explicit Generator(const mpg_effect& effect) : e(effect) {}

    std::string kernel(const std::string& name) {
        if (name == "reset") return reset();
        if (name == "prep_sim") return prep_sim();
        if (name == "simulate") return simulate();
        if (name == "spawn") return spawn();
        if (name == "prep_sub") return prep_sub();
        if (name == "subspawn") return subspawn();
        if (name == "prep_pack") return prep_pack();
        if (name == "pack") return pack();
        if (name == "prep_draw") return prep_draw();
        throw Refused("no kernel '" + name + "'");
    }

private:
    const mpg_effect& e;
    Writer w;
    int32_t bindings = 0;
    int32_t unique = 0;

    // ---- declarations --------------------------------------------------------------------------

    void head(int32_t local) {
        std::string name = e.name != nullptr ? e.name : "";
        for (char& c : name) {
            if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E || c == '\\') c = ' ';
        }
        w.line("#version 430 core");
        w.line("// Generated for the particle effect '", name, "' (mason/particle_gpu.h).");
        w.line("layout(local_size_x = ", local, ") in;");
        w.blank();
    }

    void particle() {
        w.open("struct Particle");
        for (const char* c : kColumns) w.line("float ", c, ";");
        for (const char* c : {"tint", "owner", "seed", "frame"}) w.line("uint ", c, ";");
        for (int32_t k = 0; k < e.custom_count; k++) w.line("float c", k, ";");
        w.close(";");
    }

    void capacity() { w.line("const uint CAP = ", static_cast<uint32_t>(e.capacity), ";"); }

    void buffer(const char* access, const char* type, const std::string& name) {
        w.line("layout(std430, binding = ", bindings, ") ", access, "buffer Take", bindings, " { ", type, " ", name, "[]; };");
        bindings++;
    }
    void in(const char* type, const std::string& name) { buffer("readonly ", type, name); }
    void out(const char* type, const std::string& name) { buffer("writeonly ", type, name); }
    void inout(const char* type, const std::string& name) { buffer("", type, name); }
    void uniform(const char* type, const std::string& name) { w.line("uniform ", type, " ", name, ";"); }

    // The inboxes of the sub-emitters a kernel can trigger: births where particles are born, the rest in simulate.
    template <class Each>
    void each_sub(bool birth, Each each) {
        for (int32_t k = 0; k < e.sub_emitters; k++) {
            if ((e.sub_trigger[k] == MPG_BIRTH) == birth) each(k);
        }
    }
    void sub_buffers(bool birth) {
        each_sub(birth, [this](int32_t k) {
            out("SubSpawn", cat("sub", k));
            inout("int", cat("sub", k, "_ctl"));
        });
    }
    void sub_uniforms(bool birth) {
        each_sub(birth, [this](int32_t k) { uniform("uint", cat("sub", k, "_cap")); });
    }

    void functions(unsigned use, const mpg_program* program, const char* curves) {
        if ((use & kUseKey) != 0) w.raw(kDepthKey);
        if ((use & kUseRandom) != 0) w.raw(kRandom);
        if (program != nullptr && (uses(*program, MPG_OP_NOISE) || uses(*program, MPG_OP_CURL))) w.raw(kNoise);
        if ((use & kUseColor) != 0) color_at();
        if ((use & kUseSize) != 0) size_scale();
        if ((use & kUseFade) != 0) fade();
        if (program != nullptr) curve_functions(*program, curves);
        w.blank();
    }

    // ---- the baked keys ------------------------------------------------------------------------

    // `value(k)` at key k, held at both ends, linear between.
    template <class Value>
    void keyed(const float* t, int32_t count, Value value) {
        for (int32_t k = count - 1; k >= 1; k--) {
            w.open("if (t >= ", t[k], ")");
            w.line("return ", value(k), ";");
            w.close();
            w.open("if (t > ", t[k - 1], ")");
            const float span = t[k] - t[k - 1];
            if (span > 0.0F) {
                w.line("return mix(", value(k - 1), ", ", value(k), ", clamp((t - ", t[k - 1], ") * ", 1.0F / span,
                       ", 0.0, 1.0));");
            } else {
                w.line("return ", value(k), ";");
            }
            w.close();
        }
        w.line("return ", value(0), ";");
    }

    void color_at() {
        w.blank();
        w.open("vec4 color_at(float t)");
        keyed(e.color_t, e.color_count, [this](int32_t k) {
            const float* c = e.color_rgba + static_cast<ptrdiff_t>(k) * 4;
            return cat("vec4(", c[0], ", ", c[1], ", ", c[2], ", ", c[3], ")");
        });
        w.close();
    }

    void size_scale() {
        w.blank();
        w.open("float size_scale(float t)");
        if (e.size_t_keys == nullptr) {
            w.line("return 1.0;");
        } else {
            keyed(e.size_t_keys, e.size_count, [this](int32_t k) { return number(e.size_v[k]); });
        }
        w.close();
    }

    void fade() {
        w.blank();
        w.open("float fade(float t)");
        w.line("float f = 1.0;");
        if (e.fade_in > 0.0F) {
            w.open("if (t < ", e.fade_in, ")");
            w.line("f = t * ", e.inv_fade_in, ";");
            w.close();
        }
        if (e.fade_out > 0.0F) {
            w.open("if (1.0 - t < ", e.fade_out, ")");
            w.line("f = min(f, (1.0 - t) * ", e.inv_fade_out, ");");
            w.close();
        }
        w.line("return f;");
        w.close();
    }

    void curve_functions(const mpg_program& p, const char* prefix) {
        const float* keys = p.curve_keys;
        for (int32_t c = 0; c < p.curve_count; c++) {
            const int32_t n = p.curve_lengths[c];
            w.blank();
            w.open("float curve_", prefix, c, "(float t)");
            w.open("if (t <= ", keys[0], ")");
            w.line("return ", keys[1], ";");
            w.close();
            for (int32_t i = 2; i < n; i += 2) {
                w.open("if (t <= ", keys[i], ")");
                const float span = keys[i] - keys[i - 2];
                if (span <= 0.0F) {
                    w.line("return ", keys[i + 1], ";");
                } else {
                    w.line("return ", keys[i - 1], " + (", keys[i + 1], " - ", keys[i - 1], ") * ((t - ", keys[i - 2],
                           ") / ", span, ");");
                }
                w.close();
            }
            w.line("return ", keys[n - 1], ";");
            w.close();
            keys += n;
        }
    }

    // ---- the pool's bookkeeping kernels --------------------------------------------------------

    std::string reset() {
        head(256);
        capacity();
        out("uint", "dead");
        out("int", "ctl");
        out("int", "inbox_ctl");
        w.blank();
        w.open("void main()");
        w.line("uint i = gl_GlobalInvocationID.x;");
        w.open("if (i < CAP)");
        w.line("dead[i] = CAP - 1u - i;");
        w.close();
        w.open("if (i == 0u)");
        for (int32_t c = 0; c < MPG_C_SIZE; c++) w.line("ctl[", c, "] = ", c == MPG_C_DEAD ? "int(CAP)" : "0", ";");
        w.line("inbox_ctl[0] = 0;");
        w.close();
        w.close();
        return w.take();
    }

    void dispatch_args(int32_t at, const std::string& count) {
        w.line("args[", at, "] = (", count, " + ", MPG_LOCAL - 1, "u) / ", MPG_LOCAL, "u;");
        w.line("args[", at + 1, "] = 1u;");
        w.line("args[", at + 2, "] = 1u;");
    }

    // Last frame's output becomes this frame's input.
    std::string prep_sim() {
        head(1);
        inout("int", "ctl");
        out("uint", "args");
        w.blank();
        w.open("void main()");
        w.line("ctl[", int32_t{MPG_C_IN}, "] = ctl[", int32_t{MPG_C_OUT}, "];");
        for (int32_t c : {MPG_C_OUT, MPG_C_BEHIND, MPG_C_FRONT, MPG_C_EVENTS}) w.line("ctl[", c, "] = 0;");
        dispatch_args(MPG_A_SIM, cat("uint(ctl[", int32_t{MPG_C_IN}, "])"));
        w.close();
        return w.take();
    }

    // The children in the inbox; those past inbox_cap were dropped.
    std::string prep_sub() {
        head(1);
        in("int", "inbox_ctl");
        out("uint", "args");
        uniform("uint", "inbox_cap");
        w.blank();
        w.open("void main()");
        dispatch_args(MPG_A_SUB, "min(uint(max(inbox_ctl[0], 0)), inbox_cap)");
        w.close();
        return w.take();
    }

    std::string prep_pack() {
        head(1);
        in("int", "ctl");
        out("uint", "args");
        w.blank();
        w.open("void main()");
        dispatch_args(MPG_A_PACK, cat("uint(ctl[", int32_t{MPG_C_OUT}, "])"));
        w.close();
        return w.take();
    }

    // The pool's own two DrawArraysIndirect commands; empties the inbox.
    std::string prep_draw() {
        head(1);
        capacity();
        inout("int", "ctl");
        out("uint", "args");
        inout("int", "inbox_ctl");
        uniform("uint", "inbox_cap");
        w.blank();
        w.open("void main()");
        w.line("uint front = uint(ctl[", int32_t{MPG_C_FRONT}, "]);");
        auto draw = [this](int32_t at, const std::string& count, const char* first) {
            w.line("args[", at, "] = 4u;");
            w.line("args[", at + 1, "] = ", count, ";");
            w.line("args[", at + 2, "] = 0u;");
            w.line("args[", at + 3, "] = ", first, ";");
        };
        draw(MPG_A_DRAW_BEHIND, cat("uint(ctl[", int32_t{MPG_C_BEHIND}, "])"), "0u");
        draw(MPG_A_DRAW_FRONT, "front", "CAP - front");
        w.line("int extra = inbox_ctl[0] - int(inbox_cap);");
        w.open("if (extra > 0)");
        w.line("ctl[", int32_t{MPG_C_DROPPED}, "] = ctl[", int32_t{MPG_C_DROPPED}, "] + extra;");
        w.close();
        w.line("inbox_ctl[0] = 0;");
        w.close();
        return w.take();
    }

    // ---- simulate ------------------------------------------------------------------------------

    std::string simulate() {
        if (e.update == nullptr) throw Refused("the effect has no update program");
        head(MPG_LOCAL);
        particle();
        w.raw(kSubSpawnStruct);
        w.raw(kEventStruct);
        w.blank();
        inout("Particle", "parts");
        in("uint", "alive_in");
        out("uint", "alive_out");
        out("uint", "dead");
        inout("int", "ctl");
        out("Event", "events");
        inout("int", "owner_live");
        in("float", "heights");
        in("uint", "volume");
        sub_buffers(false);
        sub_uniforms(false);
        uniform("float", "dt");
        uniform("vec3", "wind");
        uniform("vec3", "shift");
        uniform("uint", "want_events");
        uniform("uint", "event_cap");
        for (const char* v : {"field", "field_size", "vol_origin", "vol_size"}) uniform("vec4", v);
        const bool random = e.sub_emitters > 0 || uses(*e.update, MPG_OP_RANDOM) || uses(*e.update, MPG_OP_TRAIL);
        functions((random ? kUseRandom : 0U) | (e.collides != 0 ? kUseSize : 0U), e.update, "u");
        w.open("void main()");
        w.line("uint i = gl_GlobalInvocationID.x;");
        leave_if(cat("i >= uint(ctl[", int32_t{MPG_C_IN}, "])"));
        w.line("uint slot = alive_in[i];");
        w.line("Particle p = parts[slot];");
        for (const char* c : {"x", "y", "z"}) w.line("p.p", c, " = p.p", c, " + shift.", c, ";");
        w.line("float aged = p.age + dt;");
        const Vec3 at{"p.px", "p.py", "p.pz"};
        const Vec3 velocity{"p.vx", "p.vy", "p.vz"};
        w.open("if (aged * p.inv_life >= 1.0)");
        event(0, at, velocity);
        children(MPG_DEATH, at, velocity, "");
        owner_live("-1");
        w.line("int d = atomicAdd(ctl[", int32_t{MPG_C_DEAD}, "], 1);");
        w.line("dead[uint(d)] = slot;");
        w.line("return;");
        w.close();
        w.line("p.age = aged;");
        program(*e.update, "u");
        w.line("parts[slot] = p;");
        push_alive();
        w.close();
        return w.take();
    }

    void leave_if(const std::string& condition) {
        w.open("if (", condition, ")");
        w.line("return;");
        w.close();
    }

    void owner_live(const char* delta) {
        w.open("if (p.owner != 0u && (p.owner >> 8u) < uint(owner_live.length()))");
        w.line("atomicAdd(owner_live[p.owner >> 8u], ", delta, ");");
        w.close();
    }

    void push_alive() {
        w.line("int o = atomicAdd(ctl[", int32_t{MPG_C_OUT}, "], 1);");
        w.line("alive_out[uint(o)] = slot;");
    }

    // A death (0) or an impact (1), if the host wants to know and there is room.
    void event(uint32_t kind, const Vec3& at, const Vec3& v) {
        w.open("if (want_events != 0u && p.owner != 0u)");
        w.line("uint ev = uint(atomicAdd(ctl[", int32_t{MPG_C_EVENTS}, "], 1));");
        w.open("if (ev < event_cap)");
        w.line("events[ev].owner = p.owner;");
        w.line("events[ev].kind = ", kind, ";");
        w.line("events[ev].x = ", at.x, ";");
        w.line("events[ev].y = ", at.y, ";");
        w.line("events[ev].z = ", at.z, ";");
        w.line("events[ev].vx = ", v.x, ";");
        w.line("events[ev].vy = ", v.y, ";");
        w.line("events[ev].vz = ", v.z, ";");
        w.close();
        w.close();
    }

    // Appends the children of every sub-emitter with this trigger to its target's inbox. A trail emits
    // rate x dt of them, the fraction decided by `random`.
    void children(int32_t trigger, const Vec3& at, const Vec3& v, const std::string& random) {
        for (int32_t k = 0; k < e.sub_emitters; k++) {
            if (e.sub_trigger[k] != trigger) continue;
            const int32_t id = unique++;
            const std::string n = cat("sn", id);
            const std::string q = cat("sq", id);
            const std::string s = cat("si", id);
            if (trigger == MPG_TRAIL) {
                const std::string due = cat("se", id);
                w.line("float ", due, " = ", e.sub_rate[k], " * dt;");
                w.line(random, " = pcg(", random, ");");
                w.line("uint ", n, " = uint(floor(", due, ")) + (u01(", random, ") < ", due, " - floor(", due,
                       ") ? 1u : 0u);");
            } else {
                w.line("uint ", n, " = ", static_cast<uint32_t>(e.sub_count[k]), ";");
            }
            w.line("uint ", q, " = 0u;");
            w.open("while (", q, " < ", n, ")");
            w.line("uint ", s, " = uint(atomicAdd(sub", k, "_ctl[0], 1));");
            w.open("if (", s, " < sub", k, "_cap)");
            const std::string r = cat("sub", k, "[", s, "]");
            w.line(r, ".x = ", at.x, ";");
            w.line(r, ".y = ", at.y, ";");
            w.line(r, ".z = ", at.z, ";");
            w.line(r, ".vx = ", v.x, " * ", e.sub_inherit[k], ";");
            w.line(r, ".vy = ", v.y, " * ", e.sub_inherit[k], ";");
            w.line(r, ".vz = ", v.z, " * ", e.sub_inherit[k], ";");
            w.line(r, ".owner = p.owner == 0u ? 0u : (p.owner | 255u);");
            w.line(r, ".seed = pcg(p.seed ^ ((", q, " + 1u) * 0x9E3779B9u + ", static_cast<uint32_t>(k * 7919), "));");
            w.close();
            w.line(q, " = ", q, " + 1u;");
            w.close();
        }
    }

    // ---- spawn ---------------------------------------------------------------------------------

    void birth_takes(bool from_requests) {
        head(MPG_LOCAL);
        particle();
        if (from_requests) w.raw(kSpawnStruct);
        w.raw(kSubSpawnStruct);
        w.blank();
        inout("Particle", "parts");
        if (from_requests) {
            in("Spawn", "reqs");
        } else {
            in("SubSpawn", "inbox");
            in("int", "inbox_ctl");
        }
        in("uint", "dead");
        out("uint", "alive_out");
        inout("int", "ctl");
        inout("int", "owner_live");
        sub_buffers(true);
        sub_uniforms(true);
        if (from_requests) {
            uniform("uint", "req_count");
            uniform("uint", "total");
        } else {
            uniform("uint", "inbox_cap");
        }
        uniform("float", "dt");
        uniform("vec3", "wind");
        functions(kUseRandom | (e.spawn != nullptr && uses(*e.spawn, MPG_OP_COLLIDE) ? kUseSize : 0U), e.spawn, "s");
        w.open("void main()");
        w.line("uint i = gl_GlobalInvocationID.x;");
    }

    // Thread i finds its request by binary search over `first`.
    std::string spawn() {
        birth_takes(true);
        leave_if("i >= total");
        w.line("uint lo = 0u;");
        w.line("uint hi = req_count - 1u;");
        w.open("while (lo < hi)");
        w.line("uint mid = (lo + hi + 1u) / 2u;");
        w.open("if (reqs[mid].first <= i)");
        w.line("lo = mid;");
        w.otherwise();
        w.line("hi = mid - 1u;");
        w.close();
        w.close();
        w.line("Spawn r = reqs[lo];");
        w.line("uint k = i - r.first;");
        born({"r.ox", "r.oy", "r.oz"}, "vec3(r.dx, r.dy, r.dz)", "r.speed", "r.size", "vec3(r.ivx, r.ivy, r.ivz)", "r.pre",
             "r.tint", "r.seed ^ (k * 0x9E3779B9u)");
        w.close();
        return w.take();
    }

    // Children born at the parent's position with its inherited velocity, along this effect's own direction.
    std::string subspawn() {
        birth_takes(false);
        leave_if("i >= min(uint(max(inbox_ctl[0], 0)), inbox_cap)");
        w.line("SubSpawn r = inbox[i];");
        born({"r.x", "r.y", "r.z"},
             cat("vec3(", e.direction[0], ", ", e.direction[1], ", ", e.direction[2], ")"), "1.0", "1.0",
             "vec3(r.vx, r.vy, r.vz)", "0.0", "0xFFFFFFFFu", "r.seed");
        w.close();
        return w.take();
    }

    void draw_random(const char* name) {
        w.line("rng = pcg(rng);");
        w.line("float ", name, " = u01(rng);");
    }

    // Pops a free slot (counted as dropped when there is none) and initializes a particle exactly as the CPU's
    // ParticleSystem does: shape, cone, speed, lifetime, sizes, rotation, colour, frame, spawn program, births.
    void born(const Vec3& origin, const std::string& direction, const char* speed_scale, const char* size_scale_,
              const char* inherit, const char* pre, const char* tint, const char* seed) {
        w.line("int popped = atomicAdd(ctl[", int32_t{MPG_C_DEAD}, "], -1);");
        w.open("if (popped <= 0)");
        w.line("atomicAdd(ctl[", int32_t{MPG_C_DEAD}, "], 1);");
        w.line("atomicAdd(ctl[", int32_t{MPG_C_DROPPED}, "], 1);");
        w.line("return;");
        w.close();
        w.line("uint slot = dead[uint(popped - 1)];");
        w.line("Particle p = parts[slot];");
        w.line("uint rng = pcg(", seed, ");");
        w.line("vec3 dir = ", direction, ";");
        w.line("vec3 helper = abs(dir.x) < 0.9 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);");
        w.line("vec3 ub = normalize(cross(dir, helper));");
        w.line("vec3 wb = cross(dir, ub);");
        w.line("vec3 sp = vec3(0.0);");
        if (e.shape == MPG_SPHERE) {
            draw_random("rz");
            draw_random("rphi");
            draw_random("rr");
            w.line("float cz = 2.0 * rz - 1.0;");
            w.line("float phi = rphi * 6.2831855;");
            w.line("float sr = sqrt(max(0.0, 1.0 - cz * cz));");
            w.line("float rad = ", e.radius, " * pow(rr, 0.33333334);");
            w.line("sp = vec3(cos(phi) * sr * rad, cz * rad, sin(phi) * sr * rad);");
        } else if (e.shape == MPG_BOX) {
            draw_random("bx");
            draw_random("by");
            draw_random("bz");
            w.line("sp = vec3((bx * 2.0 - 1.0) * ", e.half[0], ", (by * 2.0 - 1.0) * ", e.half[1], ", (bz * 2.0 - 1.0) * ",
                   e.half[2], ");");
        } else if (e.shape == MPG_DISC) {
            draw_random("rphi");
            draw_random("rr");
            w.line("float phi = rphi * 6.2831855;");
            w.line("float rad = ", e.radius, " * sqrt(rr);");
            w.line("sp = vec3(cos(phi) * rad, 0.0, sin(phi) * rad);");
        }
        draw_random("rcos");
        draw_random("rphi2");
        draw_random("rspeed");
        w.line("float cos_t = 1.0 - rcos * ", 1.0F - e.cos_spread, ";");
        w.line("float sin_t = sqrt(max(0.0, 1.0 - cos_t * cos_t));");
        w.line("float phi2 = rphi2 * 6.2831855;");
        w.line("float speed = (", e.speed_min, " + rspeed * ", e.speed_span, ") * ", speed_scale, ";");
        w.line("vec3 lv = (dir * cos_t + ub * (cos(phi2) * sin_t) + wb * (sin(phi2) * sin_t)) * speed + ", inherit, ";");
        draw_random("rborn");
        w.line("float born = rborn * ", pre, ";");
        w.line("p.px = ", origin.x, " + sp.x + lv.x * born;");
        w.line("p.py = ", origin.y, " + sp.y + lv.y * born;");
        w.line("p.pz = ", origin.z, " + sp.z + lv.z * born;");
        w.line("p.vx = lv.x;");
        w.line("p.vy = lv.y;");
        w.line("p.vz = lv.z;");
        w.line("p.age = born;");
        draw_random("rlife");
        w.line("p.inv_life = 1.0 / (", e.life_min, " + rlife * ", e.life_span, ");");
        draw_random("rs0");
        draw_random("rs1");
        w.line("p.size0 = (", e.start_size_min, " + rs0 * ", e.start_size_span, ") * ", size_scale_, ";");
        w.line("p.size1 = (", e.end_size_min, " + rs1 * ", e.end_size_span, ") * ", size_scale_, ";");
        draw_random("rrot");
        draw_random("rspin");
        w.line("p.rot = ", e.rotation_min, " + rrot * ", e.rotation_span, ";");
        w.line("p.spin = ", e.spin_min, " + rspin * ", e.spin_span, ";");
        w.line("uint base_tint = ", tint, ";");
        if (e.color_jitter > 0.0F) {
            draw_random("rjit");
            w.line("float scale = 1.0 - ", e.color_jitter, " * rjit;");
            w.line("float tr = min(255.0, floor(float(base_tint >> 24u) * scale + 0.5));");
            w.line("float tg = min(255.0, floor(float((base_tint >> 16u) & 255u) * scale + 0.5));");
            w.line("float tb = min(255.0, floor(float((base_tint >> 8u) & 255u) * scale + 0.5));");
            w.line("p.tint = ((uint(tr) << 24u) | (uint(tg) << 16u)) | ((uint(tb) << 8u) | (base_tint & 255u));");
        } else {
            w.line("p.tint = base_tint;");
        }
        w.line("p.owner = r.owner;");
        if (e.textured != 0 && e.animate == 0 && e.frame_count > 1) {
            draw_random("rframe");
            w.line("p.frame = min(uint(rframe * ", static_cast<float>(e.frame_count), "), ",
                   static_cast<uint32_t>(e.frame_count - 1), ");");
        } else {
            w.line("p.frame = 0u;");
        }
        for (int32_t k = 0; k < e.custom_count; k++) w.line("p.c", k, " = ", e.custom_defaults[k], ";");
        w.line("p.seed = pcg(rng);");
        if (e.spawn != nullptr) program(*e.spawn, "s");
        children(MPG_BIRTH, {"p.px", "p.py", "p.pz"}, {"p.vx", "p.vy", "p.vz"}, "");
        owner_live("1");
        w.line("parts[slot] = p;");
        push_alive();
    }

    // ---- pack ----------------------------------------------------------------------------------

    std::string pack() {
        head(MPG_LOCAL);
        particle();
        w.raw(kVertexStruct);
        w.blank();
        capacity();
        in("Particle", "parts");
        in("uint", "alive_out");
        inout("int", "ctl");
        out("Vertex", "verts");
        out("Vertex", "blend");
        out("uint", "mkeys");
        out("uint", "mvals");
        inout("int", "mctl");
        w.line("uniform vec4 frames[", std::max(1, (e.frame_count + 3) / 4), "];");
        w.line("uniform vec4 planes[6];");
        for (const char* v : {"offset", "cam", "forward"}) uniform("vec3", v);
        uniform("float", "max_dist2");
        uniform("vec4", "split");
        uniform("uint", "split_mode");
        uniform("uint", "merged");
        functions(kUseKey | kUseColor | kUseSize | kUseFade, nullptr, "");
        w.open("void main()");
        w.line("uint i = gl_GlobalInvocationID.x;");
        leave_if(cat("i >= uint(ctl[", int32_t{MPG_C_OUT}, "])"));
        w.line("uint slot = alive_out[i];");
        w.line("Particle p = parts[slot];");
        w.line("float t = p.age * p.inv_life;");
        w.line("float size = (p.size0 + (p.size1 - p.size0) * t) * size_scale(t);");
        leave_if("size <= 0.0");
        w.line("vec3 rp = vec3(p.px, p.py, p.pz) + offset;");
        w.line("vec3 to_cam = rp - cam;");
        leave_if("dot(to_cam, to_cam) > max_dist2");
        w.line("float bound = size * 0.70710677;");
        if (e.stretched != 0) w.line("bound = bound + length(vec3(p.vx, p.vy, p.vz)) * ", e.stretch, ";");
        w.open("for (int q = 0; q < 6; ++q)");
        leave_if("dot(planes[q].xyz, rp) + planes[q].w < 0.0 - bound");
        w.close();
        w.line("// No split plane: everything is behind it (drawn with the first command).");
        w.line("bool behind = split_mode == 0u;");
        w.open("if (split_mode != 0u)");
        w.line("bool side = dot(split.xyz, rp) + split.w >= 0.0;");
        w.line("behind = side != (split_mode == 1u);");
        w.close();
        w.open("if (merged != 0u)");
        w.line("uint k = uint(atomicAdd(mctl[", int32_t{MPG_M_COUNT}, "], 1));");
        w.open("if (behind)");
        w.line("atomicAdd(mctl[", int32_t{MPG_M_BEHIND}, "], 1);");
        w.close();
        w.line("mkeys[k] = depth_key(dot(to_cam, forward), behind);");
        w.line("mvals[k] = k;");
        vertex("blend[k]");
        w.otherwise();
        w.line("uint k = 0u;");
        w.open("if (behind)");
        w.line("k = uint(atomicAdd(ctl[", int32_t{MPG_C_BEHIND}, "], 1));");
        w.otherwise();
        w.line("k = CAP - 1u - uint(atomicAdd(ctl[", int32_t{MPG_C_FRONT}, "], 1));");
        w.close();
        vertex("verts[k]");
        w.close();
        w.close();
        return w.take();
    }

    // The draw record, as the CPU's ParticleBatchBuilder packs it.
    void vertex(const std::string& v) {
        w.line("vec4 key = color_at(t);");
        w.line("vec4 tint = vec4(float(p.tint >> 24u), float((p.tint >> 16u) & 255u), float((p.tint >> 8u) & 255u), "
               "float(p.tint & 255u)) * 0.003921569;");
        w.line("float alpha = key.w * tint.w * fade(t);");
        w.line("vec3 rgb = vec3(key.x * tint.x, key.y * tint.y, key.z * tint.z) * alpha;");
        w.line("float angle = p.rot;");
        w.open("if (angle > 3.1415927 || angle < -3.1415927)");
        w.line("angle = angle - 6.2831855 * floor((angle + 3.1415927) / 6.2831855);");
        w.close();
        const uint32_t flags = static_cast<uint32_t>(e.flags) << 16;
        std::string frame;
        if (e.textured == 0) {
            frame = text((static_cast<uint32_t>(e.first_frame) & 0xFFFFU) | flags);
        } else {
            const auto last = static_cast<uint32_t>(e.frame_count - 1);
            if (e.animate != 0) {
                w.line("uint pick = min(uint(t * ", static_cast<float>(e.frame_count), "), ", last, ");");
            } else {
                w.line("uint pick = min(p.frame, ", last, ");");
            }
            w.line("vec4 four = frames[pick / 4u];");
            w.line("uint one = pick % 4u;");
            frame = cat("uint(one == 0u ? four.x : (one == 1u ? four.y : (one == 2u ? four.z : four.w))) | ", flags);
        }
        const float stretch = e.stretched != 0 ? e.stretch : 0.0F;
        w.line(v, ".x = rp.x;");
        w.line(v, ".y = rp.y;");
        w.line(v, ".z = rp.z;");
        w.line(v, ".color = packUnorm4x8(clamp(vec4(rgb, alpha * ", 1.0F - e.additive, "), 0.0, 1.0));");
        w.line(v, ".size_rot = packHalf2x16(vec2(size, angle));");
        w.line(v, ".frame_flags = ", frame, ";");
        w.line(v, ".axis_xy = packHalf2x16(vec2(p.vx * ", stretch, ", p.vy * ", stretch, "));");
        w.line(v, ".axis_z_soft = packHalf2x16(vec2(p.vz * ", stretch, ", ", e.softness, "));");
    }

    // ---- the stage programs --------------------------------------------------------------------

    template <class Each>
    static void instructions(const int32_t* code, int32_t length, Each each) {
        for (int32_t pc = 0; pc < length;) {
            const int32_t op = code[pc];
            if (op < 0 || op >= MPG_OP_COUNT || pc + kLengths[op] > length) throw Refused("a damaged stage program");
            each(op, code + pc + 1, pc);
            pc += kLengths[op];
        }
    }

    static bool uses(const mpg_program& p, int32_t opcode) {
        bool found = false;
        auto look = [&found, opcode](int32_t op, const int32_t*, int32_t) { found |= op == opcode; };
        instructions(p.uniform_code, p.uniform_length, look);
        instructions(p.lane_code, p.lane_length, look);
        return found;
    }

    void program(const mpg_program& p, const char* curves) {
        for (int32_t r = 0; r < p.uniform_registers; r++) w.line("float u", r, " = 0.0;");
        for (int32_t r = 0; r < p.lane_registers; r++) w.line("float r", r, " = 0.0;");
        const bool random = uses(p, MPG_OP_RANDOM) || uses(p, MPG_OP_TRAIL);
        if (random) w.line("uint prng = p.seed;");
        code(p, p.uniform_code, p.uniform_length, "u", curves);
        code(p, p.lane_code, p.lane_length, "r", curves);
        if (random) w.line("p.seed = prng;");
    }

    [[nodiscard]] std::string column(int32_t c) const {
        if (c < 0 || c >= MPG_COLUMNS + e.custom_count) throw Refused("a stage program names an unknown column");
        return c < MPG_COLUMNS ? cat("p.", kColumns[c]) : cat("p.c", c - MPG_COLUMNS);
    }

    void code(const mpg_program& p, const int32_t* from, int32_t length, const char* reg, const char* curves) {
        instructions(from, length, [&](int32_t op, const int32_t* a, int32_t pc) {
            auto r = [reg, a](int k) { return cat(reg, a[k]); };
            auto set = [this, &r](const std::string& value) { w.line(r(0), " = ", value, ";"); };
            auto binary = [&](const char* sign) { set(cat(r(1), sign, r(2))); };
            auto call = [&](const char* f) { set(cat(f, "(", r(1), ")")); };
            switch (op) {
                case MPG_OP_CONST:
                    if (a[1] < 0 || a[1] >= p.constant_count) throw Refused("a stage program names an unknown constant");
                    set(number(p.constants[a[1]]));
                    break;
                case MPG_OP_DT: set("dt"); break;
                case MPG_OP_WINDX: set("wind.x"); break;
                case MPG_OP_WINDY: set("wind.y"); break;
                case MPG_OP_WINDZ: set("wind.z"); break;
                case MPG_OP_RANDOM:
                    w.line("prng = pcg(prng);");
                    set("u01(prng)");
                    break;
                case MPG_OP_LOAD: set(column(a[1])); break;
                case MPG_OP_STORE: w.line(column(a[0]), " = ", r(1), ";"); break;
                case MPG_OP_BCAST: set(cat("u", a[1])); break;
                case MPG_OP_ADD: binary(" + "); break;
                case MPG_OP_SUB: binary(" - "); break;
                case MPG_OP_MUL: binary(" * "); break;
                case MPG_OP_DIV: binary(" / "); break;
                case MPG_OP_MIN: set(cat("min(", r(1), ", ", r(2), ")")); break;
                case MPG_OP_MAX: set(cat("max(", r(1), ", ", r(2), ")")); break;
                case MPG_OP_NEG: set(cat("0.0 - ", r(1))); break;
                case MPG_OP_ABS: call("abs"); break;
                case MPG_OP_SQRT: call("sqrt"); break;
                case MPG_OP_SIN: call("sin"); break;
                case MPG_OP_COS: call("cos"); break;
                case MPG_OP_EXP: call("exp"); break;
                case MPG_OP_FLOOR: call("floor"); break;
                case MPG_OP_SAFEINV:
                    set(cat(r(1), " > 0.000000000001 ? 1.0 / max(", r(1), ", 0.000000000001) : 0.0"));
                    break;
                case MPG_OP_LERP: set(cat(r(1), " + (", r(2), " - ", r(1), ") * ", r(3))); break;
                case MPG_OP_CLAMP: set(cat("min(max(", r(1), ", ", r(2), "), ", r(3), ")")); break;
                case MPG_OP_CURVE: set(cat("curve_", curves, a[2], "(", r(1), ")")); break;
                case MPG_OP_NOISE: set(cat("noise_full(vec3(", r(1), ", ", r(2), ", ", r(3), ")).x")); break;
                case MPG_OP_CURL: {
                    const std::string c = cat("curl_", reg, pc);
                    w.line("vec3 ", c, " = curl3(vec3(", r(3), ", ", r(4), ", ", r(5), "));");
                    w.line(r(0), " = ", c, ".x;");
                    w.line(r(1), " = ", c, ".y;");
                    w.line(r(2), " = ", c, ".z;");
                    break;
                }
                case MPG_OP_COLLIDE: move({r(0), r(1), r(2)}); break;
                case MPG_OP_TRAIL:
                    children(MPG_TRAIL, {"p.px", "p.py", "p.pz"}, {"p.vx", "p.vy", "p.vz"}, "prng");
                    break;
                default: throw Refused("an instruction only emitters have (" + std::to_string(op) + ")");
            }
        });
    }

    // ---- moving and colliding ------------------------------------------------------------------

    void free_flight(const Vec3& v) {
        w.line("p.px = p.px + ", v.x, " * dt;");
        w.line("p.py = p.py + ", v.y, " * dt;");
        w.line("p.pz = p.pz + ", v.z, " * dt;");
    }

    // ParticleSystem's collider: sub-steps of at most collision_step blocks (up to 16), each axis on its own,
    // probing the particle's edge; landing snaps onto the surface with friction, bounces settle, a hit above
    // impact_speed is an event and triggers sub-emitters.
    void move(const Vec3& v) {
        if (e.collides == 0) {
            free_flight(v);
        } else {
            w.open("if (vol_origin.w > 0.5 || field.w > 0.5)");
            w.line("float ct = p.age * p.inv_life;");
            w.line("float radius = 0.5 * (p.size0 + (p.size1 - p.size0) * ct) * size_scale(ct);");
            w.line("float ddx = ", v.x, " * dt;");
            w.line("float ddy = ", v.y, " * dt;");
            w.line("float ddz = ", v.z, " * dt;");
            w.line("float longest = max(abs(ddx), max(abs(ddy), abs(ddz)));");
            w.line("uint steps = longest > ", e.collision_step, " ? min(16u, uint(ceil(longest / ", e.collision_step,
                   "))) : 1u;");
            for (const char* c : {"x", "y", "z"}) w.line("float st", c, " = dd", c, " / float(steps);");
            for (const char* c : {"x", "y", "z"}) w.line("float m", c, " = p.p", c, ";");
            for (const char* c : {"x", "y", "z"}) w.line("bool hit_", c, " = false;");
            w.line("float impact = 0.0;");
            w.line("uint s = 0u;");
            w.open("while (s < steps)");
            axis("x", v.x, {"tx + (stx < 0.0 ? 0.0 - radius : radius)", "my", "mz"}, nullptr);
            axis("y", v.y, {"mx", "ty + (sty < 0.0 ? 0.0 - radius : radius)", "mz"}, &v);
            axis("z", v.z, {"mx", "my", "tz + (stz < 0.0 ? 0.0 - radius : radius)"}, nullptr);
            w.line("s = s + 1u;");
            w.close();
            for (const char* c : {"x", "y", "z"}) w.line("p.p", c, " = m", c, ";");
            w.open("if (impact > ", e.impact_speed, ")");
            const Vec3 at{"mx", "my", "mz"};
            event(1, at, v);
            children(MPG_COLLISION, at, v, "");
            w.close();
            w.otherwise();
            free_flight(v);
            w.close();
        }
        w.line("p.vx = ", v.x, ";");
        w.line("p.vy = ", v.y, ";");
        w.line("p.vz = ", v.z, ";");
    }

    // One axis of a sub-step; `landing` (the y axis) is the whole velocity, which friction slows.
    void axis(const std::string& c, const std::string& velocity, const Vec3& probe, const Vec3* landing) {
        w.open("if (!hit_", c, " && st", c, " != 0.0)");
        w.line("float t", c, " = m", c, " + st", c, ";");
        blocked(probe, "b" + c);
        w.open("if (b", c, ")");
        w.line("hit_", c, " = true;");
        w.line("impact = max(impact, abs(", velocity, "));");
        if (landing != nullptr) w.line("bool landed = sty < 0.0;");
        w.line(velocity, " = 0.0 - ", velocity, " * ", e.bounce, ";");
        if (landing != nullptr) {
            w.open("if (landed)");
            w.line("my = min(my, by_top + radius + 0.0001);");
            w.line(landing->x, " = ", landing->x, " * ", e.friction, ";");
            w.line(landing->z, " = ", landing->z, " * ", e.friction, ";");
            w.open("if (", velocity, " < 0.5)");
            w.line(velocity, " = 0.0;");
            w.close();
            w.close();
        }
        w.otherwise();
        w.line("m", c, " = t", c, ";");
        w.close();
        w.close();
    }

    // Declares `name` (is the point inside a cell's blocking slab, or below the height field?) and `name`_top
    // (that surface's height). The volume holds a byte of solid height per cell, x fastest, then z, then y.
    void blocked(const Vec3& at, const std::string& n) {
        w.line("bool ", n, " = false;");
        w.line("float ", n, "_top = 0.0;");
        w.open("if (vol_origin.w > 0.5)");
        w.line("float ", n, "_cx = floor(", at.x, " - vol_origin.x);");
        w.line("float ", n, "_cy = floor(", at.y, " - vol_origin.y);");
        w.line("float ", n, "_cz = floor(", at.z, " - vol_origin.z);");
        w.open("if (", n, "_cx >= 0.0 && ", n, "_cy >= 0.0 && ", n, "_cz >= 0.0 && ", n, "_cx < vol_size.x && ", n,
               "_cy < vol_size.y && ", n, "_cz < vol_size.z)");
        w.line("uint ", n, "_i = uint((", n, "_cy * vol_size.z + ", n, "_cz) * vol_size.x + ", n, "_cx);");
        w.line("float ", n, "_h = float((volume[", n, "_i / 4u] >> ((", n, "_i % 4u) * 8u)) & 255u) * 0.003921569;");
        w.line("float ", n, "_fy = (", at.y, " - vol_origin.y) - ", n, "_cy;");
        w.open("if (", n, "_h > 0.0 && (", n, "_h >= 1.0 || ", n, "_fy < ", n, "_h))");
        w.line(n, " = true;");
        w.line(n, "_top = vol_origin.y + ", n, "_cy + min(", n, "_h, 1.0);");
        w.close();
        w.close();
        w.otherwise("field.w > 0.5");
        w.line("float ", n, "_gx = floor((", at.x, " - field.x) / field.z);");
        w.line("float ", n, "_gz = floor((", at.z, " - field.y) / field.z);");
        w.open("if (", n, "_gx >= 0.0 && ", n, "_gz >= 0.0 && ", n, "_gx < field_size.x && ", n, "_gz < field_size.y)");
        w.line("float ", n, "_g = heights[uint(", n, "_gz * field_size.x + ", n, "_gx)] - field_size.z;");
        w.open("if (", at.y, " < ", n, "_g)");
        w.line(n, " = true;");
        w.line(n, "_top = ", n, "_g;");
        w.close();
        w.close();
        w.close();
    }
};

std::string merged(const std::string& kernel) {
    const std::string head = "#version 430 core\n// The particles' back-to-front sort (mason/particle_gpu.h).\n";
    const std::string threads = "layout(local_size_x = " + std::to_string(MPG_LOCAL) + ") in;\n\n";
    if (kernel == "merged_begin") return head + kMergedBegin;
    if (kernel == "cpu_keys") return head + threads + kVertexStruct + "\n" + kCpuKeysInputs + kDepthKey + kCpuKeys;
    if (kernel == "sort_pad") return head + kSortPad;
    if (kernel == "sort_local") return head + kSortLocal;
    if (kernel == "sort_global") return head + kSortGlobal;
    if (kernel == "gather") return head + threads + kVertexStruct + kGather;
    if (kernel == "merged_draw") return head + kMergedDraw;
    throw Refused("no kernel '" + kernel + "'");
}

}  // namespace

extern "C" {

int32_t mpg_abi_version(void) { return MPG_ABI_VERSION; }

const char* mpg_last_error(void) { return t_error.c_str(); }

int32_t mpg_op_length(int32_t opcode) { return opcode >= 0 && opcode < MPG_OP_COUNT ? kLengths[opcode] : 0; }

const char* mpg_source(const mpg_effect* effect, const char* kernel) {
    t_error.clear();
    if (effect == nullptr || kernel == nullptr) {
        t_error = "null effect or kernel name";
        return nullptr;
    }
    try {
        t_source = Generator(*effect).kernel(kernel);
        return t_source.c_str();
    } catch (const std::exception& refused) {
        t_error = std::string(effect->name != nullptr ? effect->name : "effect") + ": " + refused.what();
        return nullptr;
    }
}

const char* mpg_merged_source(const char* kernel) {
    t_error.clear();
    try {
        t_source = merged(kernel != nullptr ? kernel : "");
        return t_source.c_str();
    } catch (const std::exception& refused) {
        t_error = refused.what();
        return nullptr;
    }
}

}  // extern "C"
