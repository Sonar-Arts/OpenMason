// The time step and the motion helpers of a C++ game (mason/host/fixed_step.hpp, motion.hpp). The rules are input_test's and
// replication_test's. Plain CHECKs.

#include "mason/host/fixed_step.hpp"
#include "mason/host/motion.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

using mason::host::Error;
using mason::host::FixedStep;
using mason::host::Interpolator;
using mason::host::MotionPose;
using mason::host::Prediction;

template <class Call>
bool refused(const Call& call) {
    try {
        call();
    } catch (const Error&) {
        return true;
    }
    return false;
}

void test_fixed_step() {
    FixedStep step(50, 2);
    CHECK(step.advance(1000) == 0 && step.advance(1060) == 0);
    CHECK(step.take() && !step.take() && !step.ready() && step.fraction() == 0.2);
    CHECK(step.advance(1300) == 3);  // 250 wait, 100 may
    CHECK(step.take() && step.ready());
    step.restart(2000);
    CHECK(!step.take());
    CHECK(refused([] { FixedStep never(0, 2); }));
}

void test_interpolation() {
    constexpr int64_t period = 50'000'000;
    Interpolator p({.period_nanos = period, .overshoot = 0.25f, .catch_up = 2, .snap_distance = 4});
    CHECK(!p.sample(0) && !p.latest());
    const MotionPose start{0, 0, 0, 350, 5};
    p.seed(start, 0);
    CHECK(!p.receive({1, 2, 3, 370, std::numeric_limits<float>::quiet_NaN()}, start, false, 0));
    Interpolator copy = p;
    const auto half = p.sample(period + period / 2);
    CHECK(half && half->x == 0.5 && half->y == 1 && half->z == 1.5 && std::fabs(half->yaw - 360) < 1e-3f && half->pitch == 5);
    CHECK(p.receive({100, 2, 3, 0, 0}, {1, 2, 3, 10}, true, 2 * period));
    CHECK(p.latest()->x == 100 && copy.latest()->x == 1);
    CHECK(refused([] { Interpolator never(Interpolator::Settings{}); }));
}

struct Walker : Prediction::Model {
    double here = 0;
    int rewinds = 0;
    void rewind(std::span<const double> state) override { here = state[0], rewinds++; }
    void replay(std::span<const double> command, std::span<const double>, std::span<double> state) override {
        state[0] += command[0];
        here = state[0];
    }
};

void test_prediction() {
    Prediction prediction(32, 1, 1, 1e-6);
    Walker walker;
    const auto answer = [&](int32_t number, double truth) { return prediction.answered(number, std::vector<double>{truth}, walker); };
    for (int i = 1; i <= 5; i++) {
        walker.here += i;
        CHECK(prediction.predicted(std::vector<double>{static_cast<double>(i)}, std::vector<double>{walker.here}) == i);
    }
    CHECK(answer(2, 3) == Prediction::Answer::match && walker.here == 15);
    CHECK(answer(3, 3) == Prediction::Answer::rewound && walker.here == 12 && walker.rewinds == 1);  // a wall
    CHECK(answer(3, 0) == Prediction::Answer::old);
    CHECK(answer(4, 7) == Prediction::Answer::match);
    prediction.reset();
    CHECK(answer(5, 99) == Prediction::Answer::old);
    CHECK(refused([&] { answer(6, 0); }));
    CHECK(refused([&] { prediction.predicted({}, std::vector<double>{1}); }));
    CHECK(refused([] { Prediction never(0, 1, 1, 0); }));
    Prediction no_commands(4, 2, 0, 0);
    CHECK(no_commands.predicted({}, std::vector<double>{1, 2}) == 1);
}

}  // namespace

int main() {
    test_fixed_step();
    test_interpolation();
    test_prediction();
    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("host_motion ok");
    return 0;
}
