// The Mason frame profiler (mason/profile.h): nested CPU + GPU scopes over a window of frames.

#include "mason/profile.h"

#include "../render/gl_api.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <ctime>
#endif

namespace gl = cenda::gl;

namespace {

constexpr gl::GLenum kMajorVersion = 0x821B;
constexpr gl::GLenum kMinorVersion = 0x821C;
constexpr int kWorkKinds = 6;
// GL 4.6 pipeline statistics: vertices, primitives, VS, clipping output, FS, CS.
constexpr gl::GLenum kWorkTargets[kWorkKinds] = {0x82EE, 0x82EF, 0x82F0, 0x82F7, 0x82F4, 0x82F5};
constexpr const char* kWorkNames[kWorkKinds] = {"vertices", "primitives", "vs", "clipped", "fs", "cs"};
constexpr int kWorstFrames = 5;

thread_local std::string t_error;

int32_t fail(int32_t code, const char* text) {
    t_error = text;
    return code;
}

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// CPU time this thread really ran: it stands still while the thread sleeps in the driver. Windows
// counts it in 15 ms steps, too coarse for a scope, so there it is the wall clock.
double busy_now_ms() {
#if defined(_WIN32)
    return now_ms();
#else
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) * 1e3 + static_cast<double>(t.tv_nsec) / 1e6;
#endif
}

struct Scope {
    std::string name;
    int32_t parent = -1;
    bool seen = false;
};

// One bracket of a scope inside a queued frame: which queries hold its result.
struct Mark {
    int32_t scope;
    int32_t depth;
    size_t begin;  // query indices
    size_t end;
};

// One stretch of the frame with the same innermost scope, counted by kWorkKinds queries from `first`.
struct Segment {
    int32_t scope;
    size_t first;
};

// A frame between its GL commands and its results.
struct Queued {
    std::vector<gl::GLuint> queries;
    size_t used = 0;
    std::vector<Mark> marks;
    std::vector<Segment> segments;
    size_t start_stamp = 0;
    bool open = false;
    std::vector<float> cpu;  // per scope
    std::vector<float> busy;
    std::vector<float> calls;
    std::vector<double> counts;
    double cpu_ms = 0;
    double busy_ms = 0;
    double wait_ms = 0;
};

struct Stats {
    double mean, p50, p95, p99, max;
};

Stats stats_of(std::vector<float> v) {
    if (v.empty()) return {0, 0, 0, 0, 0};
    std::sort(v.begin(), v.end());
    double sum = 0;
    for (float x : v) sum += x;
    auto at = [&v](double q) {
        return static_cast<double>(v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size())))]);
    };
    return {sum / static_cast<double>(v.size()), at(0.50), at(0.95), at(0.99), static_cast<double>(v.back())};
}

void put_number(std::string& out, double v) {
    char text[40];
    std::snprintf(text, sizeof text, "%.4f", v);
    for (char* c = text; *c != 0; c++) {
        if (*c == ',') *c = '.';  // a host may have set a locale with decimal commas
    }
    out += text;
}

void put_field(std::string& out, const char* name, double v) {
    out += '"';
    out += name;
    out += "\":";
    put_number(out, v);
}

void put_stats(std::string& out, const std::vector<float>& values) {
    const Stats s = stats_of(values);
    put_field(out, "mean", s.mean);
    out += ',';
    put_field(out, "p50", s.p50);
    out += ',';
    put_field(out, "p95", s.p95);
    out += ',';
    put_field(out, "p99", s.p99);
    out += ',';
    put_field(out, "max", s.max);
}

void put_stats_object(std::string& out, const char* name, const std::vector<float>& values) {
    out += '"';
    out += name;
    out += "\":{";
    put_stats(out, values);
    out += '}';
}

}  // namespace

struct mfp_profiler {
    std::vector<Scope> scopes;
    std::vector<std::string> counters;

    int32_t kind = 0;       // the window being recorded, 0 for none
    int32_t last_kind = 0;  // the window the samples belong to
    bool frame_open = false;
    Queued ring[MFP_IN_FLIGHT];
    int slot = 0;
    int32_t stack[MFP_MAX_DEPTH] = {};
    size_t stack_mark[MFP_MAX_DEPTH] = {};
    double stack_start[MFP_MAX_DEPTH] = {};
    double stack_busy[MFP_MAX_DEPTH] = {};
    int depth = 0;
    bool counting = false;  // MFP_WORK: a segment's queries are running
    double frame_start = 0;
    double frame_busy = 0;

    // Samples, one entry per whole frame.
    std::vector<float> frame_ms, cpu_ms, busy_ms, wait_ms, gpu_ms;
    std::vector<std::vector<float>> scope_cpu, scope_busy, scope_gpu, scope_calls;  // [scope][frame]
    std::vector<std::vector<double>> scope_work;                        // [scope][kind], summed
    std::vector<std::vector<float>> counter_values;                     // [counter][frame]
    bool have_previous = false;
    gl::GLuint64 previous_start = 0;

    std::string report;
};

namespace {

size_t query(Queued& q) {
    if (q.used == q.queries.size()) {
        const size_t grow = 64;
        q.queries.resize(q.used + grow);
        gl::api().glGenQueries(static_cast<gl::GLsizei>(grow), q.queries.data() + q.used);
    }
    return q.used++;
}

size_t stamp(Queued& q) {
    const size_t i = query(q);
    gl::api().glQueryCounter(q.queries[i], gl::TIMESTAMP);
    return i;
}

gl::GLuint64 result(const Queued& q, size_t i) {
    gl::GLuint64 value = 0;
    gl::api().glGetQueryObjectui64v(q.queries[i], gl::QUERY_RESULT, &value);
    return value;
}

void end_segment(mfp_profiler* p) {
    if (!p->counting) return;
    for (gl::GLenum target : kWorkTargets) gl::api().glEndQuery(target);
    p->counting = false;
}

// The innermost scope changed: count the work from here on in it.
void begin_segment(mfp_profiler* p) {
    end_segment(p);
    if (p->depth == 0) return;
    Queued& q = p->ring[p->slot];
    Segment s{p->stack[p->depth - 1], 0};
    for (int k = 0; k < kWorkKinds; k++) {
        const size_t i = query(q);
        if (k == 0) s.first = i;
        gl::api().glBeginQuery(kWorkTargets[k], q.queries[i]);
    }
    q.segments.push_back(s);
    p->counting = true;
}

void close_scope(mfp_profiler* p) {
    p->depth--;
    Queued& q = p->ring[p->slot];
    const int32_t scope = p->stack[p->depth];
    q.cpu[static_cast<size_t>(scope)] += static_cast<float>(now_ms() - p->stack_start[p->depth]);
    q.busy[static_cast<size_t>(scope)] += static_cast<float>(busy_now_ms() - p->stack_busy[p->depth]);
    q.calls[static_cast<size_t>(scope)] += 1.f;
    if (p->kind == MFP_TIME) q.marks[p->stack_mark[p->depth]].end = stamp(q);
    else begin_segment(p);
}

// Waits for a queued frame's results and turns them into samples. A frame's own length is known only
// when the next one starts, so each harvest completes the frame before it.
void harvest(mfp_profiler* p, Queued& q) {
    if (!q.open) return;
    q.open = false;
    const size_t scopes = p->scopes.size();
    p->scope_cpu.resize(scopes);
    p->scope_busy.resize(scopes);
    p->scope_gpu.resize(scopes);
    p->scope_calls.resize(scopes);
    p->scope_work.resize(scopes, std::vector<double>(kWorkKinds, 0.0));
    p->counter_values.resize(p->counters.size());
    const size_t frame = p->cpu_ms.size();

    if (p->kind == MFP_TIME) {
        const gl::GLuint64 start = result(q, q.start_stamp);
        if (p->have_previous) p->frame_ms.push_back(static_cast<float>(static_cast<double>(start - p->previous_start) / 1e6));
        p->previous_start = start;
        p->have_previous = true;
    }
    p->cpu_ms.push_back(static_cast<float>(q.cpu_ms));
    p->busy_ms.push_back(static_cast<float>(q.busy_ms));
    p->wait_ms.push_back(static_cast<float>(q.wait_ms));
    for (size_t s = 0; s < scopes; s++) {
        p->scope_cpu[s].resize(frame + 1, 0.f);
        p->scope_busy[s].resize(frame + 1, 0.f);
        p->scope_gpu[s].resize(frame + 1, 0.f);
        p->scope_calls[s].resize(frame + 1, 0.f);
        if (s < q.cpu.size()) {
            p->scope_cpu[s][frame] = q.cpu[s];
            p->scope_busy[s][frame] = q.busy[s];
            p->scope_calls[s][frame] = q.calls[s];
        }
    }
    double total = 0;
    for (const Mark& m : q.marks) {
        const gl::GLuint64 a = result(q, m.begin);
        const gl::GLuint64 b = result(q, m.end);
        const double ms = b > a ? static_cast<double>(b - a) / 1e6 : 0.0;
        p->scope_gpu[static_cast<size_t>(m.scope)][frame] += static_cast<float>(ms);
        if (m.depth == 0) total += ms;
    }
    p->gpu_ms.push_back(static_cast<float>(total));
    for (const Segment& s : q.segments) {
        for (int k = 0; k < kWorkKinds; k++) {
            p->scope_work[static_cast<size_t>(s.scope)][static_cast<size_t>(k)] +=
                static_cast<double>(result(q, s.first + static_cast<size_t>(k)));
        }
    }
    for (size_t c = 0; c < p->counters.size(); c++) {
        p->counter_values[c].resize(frame + 1, 0.f);
        if (c < q.counts.size()) p->counter_values[c][frame] = static_cast<float>(q.counts[c]);
    }
}

void close_frame(mfp_profiler* p) {
    if (!p->frame_open) return;
    while (p->depth > 0) close_scope(p);
    end_segment(p);
    p->ring[p->slot].cpu_ms = now_ms() - p->frame_start;
    p->ring[p->slot].busy_ms = busy_now_ms() - p->frame_busy;
    p->frame_open = false;
}

// A query object keeps the target it was first used with, so each window starts with new ones.
void delete_queries(mfp_profiler* p) {
    for (Queued& q : p->ring) {
        if (q.queries.empty()) continue;
        gl::api().glDeleteQueries(static_cast<gl::GLsizei>(q.queries.size()), q.queries.data());
        q.queries.clear();
    }
}

int32_t check_name(const char* name) {
    if (name == nullptr) return fail(MFP_ERR_ARG, "null name");
    const size_t length = std::strlen(name);
    if (length == 0 || length > MFP_MAX_NAME) return fail(MFP_ERR_ARG, "a name must be 1..63 bytes");
    for (size_t i = 0; i < length; i++) {
        if (name[i] < 0x20 || name[i] > 0x7E || name[i] == '"' || name[i] == '\\') {
            return fail(MFP_ERR_ARG, "a name must be printable ASCII without quotes or backslashes");
        }
    }
    return MFP_OK;
}

void reset_samples(mfp_profiler* p) {
    for (auto* v : {&p->frame_ms, &p->cpu_ms, &p->busy_ms, &p->wait_ms, &p->gpu_ms}) v->clear();
    p->scope_cpu.clear();
    p->scope_busy.clear();
    p->scope_gpu.clear();
    p->scope_calls.clear();
    p->scope_work.clear();
    p->counter_values.clear();
    p->have_previous = false;
}

void write_scopes(mfp_profiler* p, std::string& out) {
    const double frames = static_cast<double>(std::max<size_t>(1, p->cpu_ms.size()));
    bool first = true;
    out += "\"scopes\":[";
    for (size_t s = 0; s < p->scope_cpu.size(); s++) {
        const std::vector<float>& calls = p->scope_calls[s];
        if (std::all_of(calls.begin(), calls.end(), [](float c) { return c == 0.f; })) continue;
        if (!first) out += ',';
        first = false;
        const Scope& scope = p->scopes[s];
        out += "{\"name\":\"" + scope.name + "\",\"parent\":";
        out += scope.parent < 0 ? "null" : "\"" + p->scopes[static_cast<size_t>(scope.parent)].name + "\"";
        out += ',';
        if (p->last_kind == MFP_TIME) {
            put_field(out, "calls", stats_of(calls).mean);
            out += ',';
            put_stats_object(out, "cpu", p->scope_cpu[s]);
            out += ',';
            put_field(out, "busy", stats_of(p->scope_busy[s]).mean);
            out += ',';
            put_stats_object(out, "gpu", p->scope_gpu[s]);
        } else {
            for (int k = 0; k < kWorkKinds; k++) {
                if (k > 0) out += ',';
                put_field(out, kWorkNames[k], p->scope_work[s][static_cast<size_t>(k)] / frames);
            }
        }
        out += '}';
    }
    out += ']';
}

void write_worst(mfp_profiler* p, std::string& out) {
    std::vector<size_t> order(p->frame_ms.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [p](size_t a, size_t b) { return p->frame_ms[a] > p->frame_ms[b]; });
    order.resize(std::min<size_t>(order.size(), kWorstFrames));
    out += "\"worst\":[";
    for (size_t i = 0; i < order.size(); i++) {
        const size_t f = order[i];
        if (i > 0) out += ',';
        out += "{\"frame\":" + std::to_string(f) + ',';
        put_field(out, "frame_ms", p->frame_ms[f]);
        out += ',';
        put_field(out, "cpu_ms", p->cpu_ms[f]);
        out += ',';
        put_field(out, "gpu_ms", p->gpu_ms[f]);
        out += ",\"scopes\":[";
        bool first = true;
        for (size_t s = 0; s < p->scope_cpu.size(); s++) {
            if (p->scope_calls[s][f] == 0.f) continue;
            if (!first) out += ',';
            first = false;
            out += "{\"name\":\"" + p->scopes[s].name + "\",";
            put_field(out, "cpu", p->scope_cpu[s][f]);
            out += ',';
            put_field(out, "gpu", p->scope_gpu[s][f]);
            out += '}';
        }
        out += "]}";
    }
    out += ']';
}

}  // namespace

extern "C" {

int32_t mfp_abi_version(void) { return MFP_ABI_VERSION; }

const char* mfp_last_error(void) { return t_error.c_str(); }

mfp_profiler* mfp_create(void) {
    t_error.clear();
    mfp_profiler* p = new (std::nothrow) mfp_profiler();
    if (p == nullptr) t_error = "out of memory";
    return p;
}

int32_t mfp_scope(mfp_profiler* p, const char* name) {
    t_error.clear();
    if (p == nullptr) return fail(MFP_ERR_ARG, "null profiler");
    const int32_t checked = check_name(name);
    if (checked != MFP_OK) return checked;
    for (size_t i = 0; i < p->scopes.size(); i++) {
        if (p->scopes[i].name == name) return static_cast<int32_t>(i);
    }
    p->scopes.push_back(Scope{name});
    return static_cast<int32_t>(p->scopes.size() - 1);
}

int32_t mfp_counter(mfp_profiler* p, const char* name) {
    t_error.clear();
    if (p == nullptr) return fail(MFP_ERR_ARG, "null profiler");
    const int32_t checked = check_name(name);
    if (checked != MFP_OK) return checked;
    for (size_t i = 0; i < p->counters.size(); i++) {
        if (p->counters[i] == name) return static_cast<int32_t>(i);
    }
    p->counters.emplace_back(name);
    return static_cast<int32_t>(p->counters.size() - 1);
}

int32_t mfp_start(mfp_profiler* p, int32_t kind) {
    t_error.clear();
    if (p == nullptr || (kind != MFP_TIME && kind != MFP_WORK)) {
        return fail(MFP_ERR_ARG, "null profiler, or neither MFP_TIME nor MFP_WORK");
    }
    if (p->kind != 0) return fail(MFP_ERR_STATE, "a window is already being recorded: call mfp_stop first");
    if (!gl::loaded()) return fail(MFP_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
    if (kind == MFP_WORK) {
        gl::GLint major = 0;
        gl::GLint minor = 0;
        gl::api().glGetIntegerv(kMajorVersion, &major);
        gl::api().glGetIntegerv(kMinorVersion, &minor);
        if (major * 10 + minor < 46) return fail(MFP_ERR_GL, "pipeline statistics need GL 4.6");
    }
    reset_samples(p);
    delete_queries(p);
    p->kind = p->last_kind = kind;
    p->frame_open = false;
    p->slot = 0;
    p->depth = 0;
    return MFP_OK;
}

int32_t mfp_stop(mfp_profiler* p) {
    t_error.clear();
    if (p == nullptr) return fail(MFP_ERR_ARG, "null profiler");
    if (p->kind == 0) return 0;
    close_frame(p);
    for (int i = 1; i <= MFP_IN_FLIGHT; i++) harvest(p, p->ring[(p->slot + i) % MFP_IN_FLIGHT]);
    if (p->kind == MFP_TIME && !p->cpu_ms.empty()) {
        // The last frame's length was never known: drop it, so every sample describes the same frames.
        for (auto* v : {&p->cpu_ms, &p->busy_ms, &p->wait_ms, &p->gpu_ms}) v->pop_back();
        for (auto* set : {&p->scope_cpu, &p->scope_busy, &p->scope_gpu, &p->scope_calls, &p->counter_values}) {
            for (auto& v : *set) {
                if (!v.empty()) v.pop_back();
            }
        }
    }
    p->kind = 0;
    return static_cast<int32_t>(p->cpu_ms.size());
}

int32_t mfp_frame(mfp_profiler* p) {
    t_error.clear();
    if (p == nullptr) return fail(MFP_ERR_ARG, "null profiler");
    if (p->kind == 0) return MFP_OK;
    close_frame(p);
    p->slot = (p->slot + 1) % MFP_IN_FLIGHT;
    Queued& q = p->ring[p->slot];
    const double before = now_ms();
    harvest(p, q);
    const double after = now_ms();
    q.used = 0;
    q.marks.clear();
    q.segments.clear();
    q.cpu.assign(p->scopes.size(), 0.f);
    q.busy.assign(p->scopes.size(), 0.f);
    q.calls.assign(p->scopes.size(), 0.f);
    q.counts.assign(p->counters.size(), 0.0);
    q.wait_ms = after - before;
    q.open = true;
    if (p->kind == MFP_TIME) q.start_stamp = stamp(q);
    p->frame_start = now_ms();
    p->frame_busy = busy_now_ms();
    p->frame_open = true;
    return MFP_OK;
}

int32_t mfp_begin(mfp_profiler* p, int32_t scope) {
    if (p == nullptr) return fail(MFP_ERR_ARG, "null profiler");
    if (!p->frame_open) return MFP_OK;
    if (scope < 0 || static_cast<size_t>(scope) >= p->scopes.size()) return fail(MFP_ERR_ARG, "unknown scope");
    if (p->depth == MFP_MAX_DEPTH) return fail(MFP_ERR_STATE, "scopes nested too deep");
    Queued& q = p->ring[p->slot];
    if (q.cpu.size() < p->scopes.size()) {
        q.cpu.resize(p->scopes.size(), 0.f);
        q.busy.resize(p->scopes.size(), 0.f);
        q.calls.resize(p->scopes.size(), 0.f);
    }
    Scope& s = p->scopes[static_cast<size_t>(scope)];
    if (!s.seen) {
        s.seen = true;
        s.parent = p->depth > 0 ? p->stack[p->depth - 1] : -1;
    }
    p->stack[p->depth] = scope;
    if (p->kind == MFP_TIME) {
        p->stack_mark[p->depth] = q.marks.size();
        const size_t at = stamp(q);
        q.marks.push_back(Mark{scope, p->depth, at, at});
    }
    p->depth++;
    if (p->kind == MFP_WORK) begin_segment(p);
    p->stack_start[p->depth - 1] = now_ms();
    p->stack_busy[p->depth - 1] = busy_now_ms();
    return MFP_OK;
}

int32_t mfp_end(mfp_profiler* p, int32_t scope) {
    if (p == nullptr) return fail(MFP_ERR_ARG, "null profiler");
    if (!p->frame_open) return MFP_OK;
    if (p->depth == 0 || p->stack[p->depth - 1] != scope) {
        return fail(MFP_ERR_STATE, "the scope to end is not the innermost open one");
    }
    close_scope(p);
    return MFP_OK;
}

int32_t mfp_count(mfp_profiler* p, int32_t counter, double value) {
    if (p == nullptr) return fail(MFP_ERR_ARG, "null profiler");
    if (!p->frame_open) return MFP_OK;
    if (counter < 0 || static_cast<size_t>(counter) >= p->counters.size()) return fail(MFP_ERR_ARG, "unknown counter");
    Queued& q = p->ring[p->slot];
    if (q.counts.size() < p->counters.size()) q.counts.resize(p->counters.size(), 0.0);
    q.counts[static_cast<size_t>(counter)] += value;
    return MFP_OK;
}

const char* mfp_report(mfp_profiler* p) {
    if (p == nullptr || p->kind != 0 || p->last_kind == 0) return "{}";
    std::string& out = p->report;
    out = p->last_kind == MFP_TIME ? "{\"kind\":\"time\"," : "{\"kind\":\"work\",";
    out += "\"frames\":" + std::to_string(p->cpu_ms.size()) + ',';
    if (p->last_kind == MFP_TIME) {
        put_stats_object(out, "frame_ms", p->frame_ms);
        out += ',';
        put_stats_object(out, "cpu_ms", p->cpu_ms);
        out += ',';
        put_stats_object(out, "busy_ms", p->busy_ms);
        out += ',';
        put_stats_object(out, "wait_ms", p->wait_ms);
        out += ',';
        put_stats_object(out, "gpu_ms", p->gpu_ms);
        out += ',';
    }
    write_scopes(p, out);
    out += ",\"counters\":[";
    for (size_t c = 0; c < p->counter_values.size(); c++) {
        if (c > 0) out += ',';
        out += "{\"name\":\"" + p->counters[c] + "\",";
        put_stats(out, p->counter_values[c]);
        out += '}';
    }
    out += ']';
    if (p->last_kind == MFP_TIME) {
        out += ',';
        write_worst(p, out);
    }
    out += '}';
    return out.c_str();
}

void mfp_destroy(mfp_profiler* p) {
    if (p == nullptr) return;
    if (gl::loaded()) delete_queries(p);
    delete p;
}

}  // extern "C"
