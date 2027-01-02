// How a client moves what a server tells it about, over mason/replication.h: Interpolator plays one copy's snapshots back as
// smooth motion, Prediction corrects what the client simulates itself.
//
//     mason::host::Interpolator motion({.period_nanos = 50'000'000, .overshoot = 0.25f, .catch_up = 2, .snap_distance = 4});
//     if (motion.receive(snapshot, shown, absolute, now)) put_there_at_once();
//     if (const auto pose = motion.sample(now)) draw(pose->x, pose->y, pose->z, pose->yaw);
//
//     mason::host::Prediction prediction(64, 3, 2, 1e-3);      // 64 commands kept, 3 numbers a state, 2 a command
//     const int32_t number = prediction.predicted(command, after);   // sent along with the command
//     prediction.answered(number, truth, model);                     // the server's answer: the model goes back and replays
//
// THREADS. An Interpolator belongs to one thread at a time. A Prediction may be used from any; the model is called under its
// lock and may use it.
#pragma once

#include "mason/host/error.hpp"
#include "mason/replication.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace mason::host {

// Positions are world units, yaw and pitch degrees.
struct MotionPose {
    double x = 0, y = 0, z = 0;
    float yaw = 0, pitch = 0;
};

namespace detail {

inline int32_t check_motion(int32_t result) {
    if (result < 0) throw Error(std::string("replication: ") + mrp_last_error());
    return result;
}

}  // namespace detail

// Each snapshot is a segment of one expected period. A burst plays evenly from a queue; when none comes, the motion runs on a
// little and eases back. Times are nanoseconds of any steady clock. Copy it freely.
class Interpolator {
public:
    struct Settings {
        int64_t period_nanos = 0;  // between two snapshots
        float overshoot = 0;       // how far the motion runs on past the last one, 0 to 1 of a period
        int32_t catch_up = 1;      // from this many waiting snapshots on, segments play in half the time
        double snap_distance = 0;  // an absolute pose further than this from the copy is a jump and does not slide
    };

    explicit Interpolator(const Settings& settings) : state_((static_cast<size_t>(mrp_interp_size()) + 7) / 8) {
        mrp_interp_config config{};
        config.period_ns = settings.period_nanos;
        config.overshoot = settings.overshoot;
        config.catch_up = settings.catch_up;
        config.snap_distance = settings.snap_distance;
        detail::check_motion(mrp_interp_init(state_.data(), &config));
    }

    // Starts over at rest here.
    void seed(const MotionPose& at, int64_t now) {
        detail::check_motion(mrp_interp_seed(state_.data(), at.x, at.y, at.z, at.yaw, at.pitch, now));
    }

    // The next snapshot; a NaN pitch keeps the last one. shown: where the copy is displayed now (its pitch does not matter).
    // absolute: it may be a jump. Returns true when it is one: the copy belongs there at once.
    bool receive(const MotionPose& next, const MotionPose& shown, bool absolute, int64_t now) {
        return detail::check_motion(mrp_interp_receive(state_.data(), next.x, next.y, next.z, next.yaw, next.pitch, shown.x, shown.y, shown.z,
                                                       shown.yaw, absolute ? 1 : 0, now)) == 1;
    }

    // Where the copy is now; nothing before the first snapshot.
    std::optional<MotionPose> sample(int64_t now) {
        double out[5] = {};
        return pose(mrp_interp_sample(state_.data(), now, out), out);
    }

    // The newest snapshot received, played or not.
    std::optional<MotionPose> latest() const {
        double out[5] = {};
        return pose(mrp_interp_latest(state_.data(), out), out);
    }

private:
    static std::optional<MotionPose> pose(int32_t result, const double (&out)[5]) {
        if (detail::check_motion(result) == 0) return std::nullopt;
        return MotionPose{out[0], out[1], out[2], static_cast<float>(out[3]), static_cast<float>(out[4])};
    }

    std::vector<int64_t> state_;  // whole words, for its alignment
};

// What a state and a command are, and how a command is carried out, is the host's.
class Prediction {
public:
    // The host's simulation. What the spans show is overwritten by the next call.
    class Model {
    public:
        virtual ~Model() = default;
        // Go back to the server's state.
        virtual void rewind(std::span<const double> state) = 0;
        // Carry a command out again. predicted: the state it led to the first time. state: the one before it, to be replaced by the
        // one after it.
        virtual void replay(std::span<const double> command, std::span<const double> predicted, std::span<double> state) = 0;
    };

    enum class Answer {
        old,     // already answered, or from before a reset
        match,   // predicted right
        rewound  // the model went back and replayed
    };

    // capacity: commands kept; the oldest are forgotten first. A state has 1 to 16 numbers, a command 0 to 16. Two states are the
    // same when no number differs by more than the tolerance.
    Prediction(int32_t capacity, int32_t state_axes, int32_t command_axes, double tolerance)
        : predict_(mrp_predict_create(capacity, state_axes, command_axes, tolerance)) {
        if (!predict_) throw Error(std::string("replication: ") + mrp_last_error());
        command_.resize(static_cast<size_t>(command_axes));
        predicted_.resize(static_cast<size_t>(state_axes));
        state_.resize(static_cast<size_t>(state_axes));
    }

    // A command was carried out here and led to this state. Returns its number (1, 2, ...), to be sent along.
    int32_t predicted(std::span<const double> command, std::span<const double> after) {
        const std::lock_guard lock(mutex_);
        take(command, command_);
        take(after, state_);
        return detail::check_motion(mrp_predict_push(predict_.get(), command_.data(), state_.data()));
    }

    // The server's state after the command of this number.
    Answer answered(int32_t number, std::span<const double> truth, Model& model) {
        const std::lock_guard lock(mutex_);
        take(truth, state_);
        const int32_t answer = detail::check_motion(mrp_predict_ack(predict_.get(), number, state_.data()));
        if (answer != MRP_ACK_REWIND) return answer == MRP_ACK_OLD ? Answer::old : Answer::match;
        model.rewind(state_);
        while (detail::check_motion(mrp_predict_replay(predict_.get(), command_.data(), predicted_.data())) > 0) {
            model.replay(command_, predicted_, state_);
            detail::check_motion(mrp_predict_replayed(predict_.get(), state_.data()));
        }
        return Answer::rewound;
    }

    // The state was set, not predicted: answers to earlier commands no longer matter.
    void reset() {
        const std::lock_guard lock(mutex_);
        detail::check_motion(mrp_predict_reset(predict_.get()));
    }

private:
    struct Destroy {
        void operator()(mrp_predict* p) const { mrp_predict_destroy(p); }
    };

    static void take(std::span<const double> from, std::vector<double>& into) {
        if (from.size() < into.size()) {
            throw Error("a prediction needs " + std::to_string(into.size()) + " numbers, not " + std::to_string(from.size()));
        }
        std::copy_n(from.begin(), into.size(), into.begin());
    }

    std::recursive_mutex mutex_;
    std::unique_ptr<mrp_predict, Destroy> predict_;
    std::vector<double> command_, predicted_, state_;
};

}  // namespace mason::host
