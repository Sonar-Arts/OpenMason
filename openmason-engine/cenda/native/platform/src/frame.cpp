// The pace of frames.

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>  // before GLFW, which defines one of its macros
#endif

#include "internal.hpp"

#include <algorithm>
#include <chrono>
#include <limits>
#include <thread>

using namespace mason::platform;

namespace {

void sleep(int64_t nanoseconds) {
#ifdef _WIN32
    // Sleep() goes by a clock of 15.6 ms there, which is a whole frame.
    static const HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    LARGE_INTEGER due;
    due.QuadPart = -(nanoseconds / 100);
    if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
        WaitForSingleObject(timer, INFINITE);
    } else {
        Sleep(static_cast<DWORD>(nanoseconds / 1'000'000));
    }
#else
    std::this_thread::sleep_for(std::chrono::nanoseconds(nanoseconds));
#endif
}

}  // namespace

extern "C" {

int32_t mpl_frame_begin(mpl_frames* f, const mpl_window* w) {
    if (mpl_window_closing(w)) return 0;
    f->begun = now();
    if (!f->started) {
        f->started = 1;
        f->last = f->begun;
    }
    return 1;
}

float mpl_frame_step(mpl_frames* f, int64_t at) {
    const int64_t passed = f->started ? at - f->last : 0;
    f->started = 1;
    f->last = at;
    return std::clamp(static_cast<float>(passed) / 1'000'000'000.0f, 0.0f, f->most_delta);
}

float mpl_frame_delta(mpl_frames* f) { return mpl_frame_step(f, now()); }

int64_t mpl_frame_budget(int32_t vsync, int32_t refresh_hz, int32_t most_fps) {
    constexpr int32_t kNone = std::numeric_limits<int32_t>::max();
    int32_t rate = kNone;
    if (vsync && refresh_hz > 0) rate = std::min(rate, refresh_hz);
    if (most_fps > 0) rate = std::min(rate, most_fps);
    return rate == kNone ? 0 : 1'000'000'000 / rate;
}

int64_t mpl_frame_rest(int64_t budget, int64_t taken) {
    const int64_t rest = budget - taken;
    return rest >= 1'000'000 ? rest : 0;
}

void mpl_frame_end(mpl_frames* f, mpl_window* w, int64_t budget) {
    mpl_window_swap(w);
    if (const int64_t rest = mpl_frame_rest(budget, now() - f->begun)) sleep(rest);
}

}  // extern "C"
