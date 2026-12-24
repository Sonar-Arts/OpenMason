// The client's own side of motion in Mason entity replication (mason/replication.h): playing received
// snapshots back smoothly, and correcting what was predicted here.

#include "common.hpp"

#include <algorithm>
#include <type_traits>

using namespace mason::replication;

namespace {

constexpr int32_t kMaxWaiting = 8;

struct Snapshot {
    double x, y, z;
    float yaw, pitch;
};

struct Interp {
    mrp_interp_config config;
    Snapshot from, to;   // the segment playing
    Snapshot latest;     // received, played or not
    int64_t start_ns;
    int64_t duration_ns;
    int32_t started;     // has a snapshot at all
    int32_t head, waiting;
    int32_t reserved;
    Snapshot queue[kMaxWaiting];
};
static_assert(std::is_trivially_copyable_v<Interp> && alignof(Interp) == 8);

float turn(float from, float to, float t) {
    return from + static_cast<float>(std::remainder(static_cast<double>(to - from), 360.0)) * t;
}

void write(const Snapshot& s, double out[5]) {
    out[0] = s.x;
    out[1] = s.y;
    out[2] = s.z;
    out[3] = static_cast<double>(s.yaw);
    out[4] = static_cast<double>(s.pitch);
}

void seed(Interp& p, const Snapshot& at, int64_t now) {
    p.from = p.to = p.latest = at;
    p.start_ns = now;
    p.duration_ns = p.config.period_ns;
    p.head = p.waiting = 0;
    p.started = 1;
}

Interp* interp(void* state) { return static_cast<Interp*>(state); }

}  // namespace

int32_t mrp_interp_size(void) { return static_cast<int32_t>(sizeof(Interp)); }

int32_t mrp_interp_init(void* state, const mrp_interp_config* config) {
    clear_error();
    if (state == nullptr || config == nullptr || config->period_ns < 2 || !(config->overshoot >= 0) ||
        !(config->overshoot <= 1) || config->catch_up < 1 || !(config->snap_distance >= 0)) {
        return fail(MRP_ERR_ARG, "interpolation needs a period, an overshoot of 0..1 and a snap distance");
    }
    Interp fresh{};
    fresh.config = *config;
    std::memcpy(state, &fresh, sizeof(fresh));
    return MRP_OK;
}

int32_t mrp_interp_seed(void* state, double x, double y, double z, float yaw, float pitch, int64_t now_ns) {
    if (state == nullptr) return fail(MRP_ERR_ARG, "null state");
    seed(*interp(state), {x, y, z, yaw, pitch}, now_ns);
    return MRP_OK;
}

int32_t mrp_interp_receive(void* state, double x, double y, double z, float yaw, float pitch, double shown_x,
                           double shown_y, double shown_z, float shown_yaw, int32_t absolute, int64_t now_ns) {
    if (state == nullptr) return fail(MRP_ERR_ARG, "null state");
    Interp& p = *interp(state);
    const Snapshot next{x, y, z, yaw, std::isnan(pitch) ? p.latest.pitch : pitch};
    if (absolute != 0) {
        const double dx = x - shown_x;
        const double dy = y - shown_y;
        const double dz = z - shown_z;
        if (dx * dx + dy * dy + dz * dz > p.config.snap_distance * p.config.snap_distance) {
            seed(p, next, now_ns);
            return 1;
        }
    }
    if (p.started == 0) {
        seed(p, next, now_ns);
        return 0;
    }
    p.latest = next;
    if (p.waiting == 0 && now_ns - p.start_ns >= p.duration_ns) {
        // Nothing is playing: set off from wherever the copy is shown.
        p.from = {shown_x, shown_y, shown_z, shown_yaw, p.to.pitch};
        p.to = next;
        p.start_ns = now_ns;
        p.duration_ns = p.config.period_ns;
        return 0;
    }
    if (p.waiting == kMaxWaiting) {  // too far behind: skip the oldest
        p.head = (p.head + 1) % kMaxWaiting;
        p.waiting--;
    }
    p.queue[(p.head + p.waiting) % kMaxWaiting] = next;
    p.waiting++;
    return 0;
}

int32_t mrp_interp_sample(void* state, int64_t now_ns, double out[5]) {
    if (state == nullptr || out == nullptr) return fail(MRP_ERR_ARG, "null state");
    Interp& p = *interp(state);
    if (p.started == 0) return 0;
    // A finished segment hands over to the next one where it ended, not now: the timeline stays even.
    while (p.waiting > 0 && now_ns - p.start_ns >= p.duration_ns) {
        p.from = p.to;
        p.to = p.queue[p.head];
        p.head = (p.head + 1) % kMaxWaiting;
        p.waiting--;
        p.start_ns += p.duration_ns;
        p.duration_ns = p.waiting >= p.config.catch_up ? p.config.period_ns / 2 : p.config.period_ns;
    }
    float t = static_cast<float>(now_ns - p.start_ns) / static_cast<float>(p.duration_ns);
    if (t > 1.0f) {
        const float over = t - 1.0f;
        const float most = p.config.overshoot;
        t = 1.0f + (over <= most ? over : std::max(0.0f, 2.0f * most - over));
    }
    t = std::max(t, 0.0f);
    const auto at = static_cast<double>(t);
    write({p.from.x + (p.to.x - p.from.x) * at, p.from.y + (p.to.y - p.from.y) * at,
           p.from.z + (p.to.z - p.from.z) * at, turn(p.from.yaw, p.to.yaw, t),
           p.from.pitch + (p.to.pitch - p.from.pitch) * t},
          out);
    return 1;
}

int32_t mrp_interp_latest(const void* state, double out[5]) {
    if (state == nullptr || out == nullptr) return fail(MRP_ERR_ARG, "null state");
    const auto& p = *static_cast<const Interp*>(state);
    if (p.started == 0) return 0;
    write(p.latest, out);
    return 1;
}

// ── prediction ──────────────────────────────────────────────────────────────

namespace {

struct Step {
    int32_t number;
    std::array<double, MRP_MAX_AXES> command;
    std::array<double, MRP_MAX_AXES> state;
};

}  // namespace

struct mrp_predict {
    std::vector<Step> steps;  // a ring of the commands not answered yet, consecutive numbers
    size_t head = 0, count = 0;
    size_t state_axes = 0, command_axes = 0;
    double tolerance = 0;
    int32_t last = 0;      // the last number given
    int32_t answered = 0;  // the last number answered, or forgotten by a reset
    size_t replay = 0;     // the next step to replay; == count: none

    Step& step(size_t i) { return steps[(head + i) % steps.size()]; }

    void drop(size_t n) {
        head = (head + n) % steps.size();
        count -= n;
    }
};

mrp_predict* mrp_predict_create(int32_t capacity, int32_t state_axes, int32_t command_axes, double tolerance) {
    clear_error();
    if (capacity < 1 || state_axes < 1 || state_axes > MRP_MAX_AXES || command_axes < 0 ||
        command_axes > MRP_MAX_AXES || !(tolerance >= 0)) {
        fail(MRP_ERR_ARG, "a prediction needs a capacity, 1..16 state axes, 0..16 command axes and a tolerance");
        return nullptr;
    }
    try {
        auto* p = new mrp_predict;
        try {
            p->steps.resize(static_cast<size_t>(capacity));
        } catch (...) {
            delete p;
            throw;
        }
        p->state_axes = static_cast<size_t>(state_axes);
        p->command_axes = static_cast<size_t>(command_axes);
        p->tolerance = tolerance;
        return p;
    } catch (const std::bad_alloc&) {
        fail(MRP_ERR_ALLOC, "out of memory");
        return nullptr;
    }
}

void mrp_predict_destroy(mrp_predict* predict) { delete predict; }

int32_t mrp_predict_reset(mrp_predict* predict) {
    if (predict == nullptr) return fail(MRP_ERR_ARG, "null prediction");
    predict->head = predict->count = predict->replay = 0;
    predict->answered = predict->last;
    return MRP_OK;
}

int32_t mrp_predict_push(mrp_predict* predict, const double* command, const double* state) {
    if (predict == nullptr || state == nullptr || (command == nullptr && predict->command_axes > 0)) {
        return fail(MRP_ERR_ARG, "null prediction, command or state");
    }
    mrp_predict& p = *predict;
    if (p.last == INT32_MAX) return fail(MRP_ERR_ARG, "out of numbers");
    if (p.count == p.steps.size()) p.drop(1);
    Step& s = p.step(p.count++);
    s.number = ++p.last;
    std::copy_n(command, p.command_axes, s.command.begin());
    std::copy_n(state, p.state_axes, s.state.begin());
    p.replay = p.count;
    return p.last;
}

int32_t mrp_predict_ack(mrp_predict* predict, int32_t number, const double* state) {
    if (predict == nullptr || state == nullptr) return fail(MRP_ERR_ARG, "null prediction or state");
    mrp_predict& p = *predict;
    if (number > p.last) return fail(MRP_ERR_ARG, "a number that was never given");
    if (number <= p.answered) return MRP_ACK_OLD;
    p.answered = number;
    bool match = false;
    while (p.count > 0 && p.step(0).number <= number) {
        const Step& s = p.step(0);
        if (s.number == number) {
            match = true;
            for (size_t i = 0; i < p.state_axes; i++) match &= std::fabs(s.state[i] - state[i]) <= p.tolerance;
        }
        p.drop(1);
    }
    p.replay = match ? p.count : 0;
    return match ? MRP_ACK_MATCH : MRP_ACK_REWIND;
}

int32_t mrp_predict_replay(mrp_predict* predict, double* command, double* state) {
    if (predict == nullptr || state == nullptr || (command == nullptr && predict->command_axes > 0)) {
        return fail(MRP_ERR_ARG, "null prediction, command or state");
    }
    if (predict->replay >= predict->count) return 0;
    const Step& s = predict->step(predict->replay);
    std::copy_n(s.command.begin(), predict->command_axes, command);
    std::copy_n(s.state.begin(), predict->state_axes, state);
    return s.number;
}

int32_t mrp_predict_replayed(mrp_predict* predict, const double* state) {
    if (predict == nullptr || state == nullptr) return fail(MRP_ERR_ARG, "null prediction or state");
    if (predict->replay >= predict->count) return fail(MRP_ERR_ARG, "nothing is being replayed");
    std::copy_n(state, predict->state_axes, predict->step(predict->replay++).state.begin());
    return MRP_OK;
}
