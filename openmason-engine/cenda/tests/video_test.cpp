// Plain-assert checks for the Cenda video decoder (cmv_*), over a tiny MPEG-1 program stream:
// fixtures/video/grey12_64x48_24fps.mpg = 64x48, 24 fps, 12 intra-only frames, frame i a flat grey
// of level i * 20, made with
//   python3 -c "import sys; [sys.stdout.buffer.write(bytes([i*20]*3)*(64*48)) for i in range(12)]" |
//   ffmpeg -f rawvideo -pix_fmt rgb24 -s 64x48 -r 24 -i - -c:v mpeg1video -q:v 1 -bf 0 -g 1 -an -f mpeg out.mpg
// so a decoded frame is identified by its grey level despite the compression. The Java side
// re-tests the same contract through FFM (CendaVideoTest).

#include "cenda/video.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
}

constexpr int32_t kW = 64;
constexpr int32_t kH = 48;
constexpr int32_t kFrames = 12;
constexpr int kTolerance = 4;  // grey level after YCbCr round trip + quantisation

std::vector<uint8_t> read_file(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// True when every pixel is grey `level` (within tolerance) with alpha 255.
bool is_frame(const std::vector<uint8_t>& rgba, int32_t stride, int index) {
    const int level = index * 20;
    for (int32_t y = 0; y < kH; ++y) {
        for (int32_t x = 0; x < kW; ++x) {
            const uint8_t* p = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(stride)
                               + static_cast<size_t>(x) * 4;
            for (int c = 0; c < 3; ++c) {
                if (std::abs(static_cast<int>(p[c]) - level) > kTolerance) return false;
            }
            if (p[3] != 255) return false;
        }
    }
    return true;
}

void test_info_and_frames(const std::vector<uint8_t>& clip) {
    cmv_video* v = cmv_open_memory(clip.data(), static_cast<int64_t>(clip.size()));
    check(v != nullptr, "fixture opens");
    if (v == nullptr) {
        std::fprintf(stderr, "  error: %s\n", cmv_last_error());
        return;
    }

    int32_t w = 0, h = 0, count = 0;
    double fps = 0, duration = 0;
    check(cmv_info(v, &w, &h, &fps, &duration, &count) == CMV_OK, "info ok");
    check(w == kW && h == kH, "size 64x48");
    check(std::fabs(fps - 24.0) < 1e-9, "24 fps");
    check(count == kFrames, "12 frames");
    check(std::fabs(duration - 0.5) < 1e-9, "duration 0.5 s");
    check(cmv_info(v, nullptr, nullptr, nullptr, nullptr, nullptr) == CMV_OK, "info with null outputs");
    check(cmv_info(nullptr, &w, &h, &fps, &duration, &count) == CMV_ERR_ARG, "info null handle");

    const int32_t stride = kW * 4 + 16;  // padded rows: the stride is honoured
    std::vector<uint8_t> dst(static_cast<size_t>(stride) * kH, 0);

    // Every frame in order, sampled at the middle of its display interval.
    bool all = true;
    for (int i = 0; i < kFrames; ++i) {
        const int64_t got = cmv_frame_at(v, (i + 0.5) / 24.0, dst.data(), stride);
        all = all && got == i && is_frame(dst, stride, i);
    }
    check(all, "frames decode in order with the right grey level");

    // Exact frame boundaries: frame 3 starts at 3/24 s (the 1e-6 guard absorbs rounding).
    check(cmv_frame_at(v, 3.0 / 24.0, dst.data(), stride) == 3, "boundary 3/24 -> frame 3");
    check(is_frame(dst, stride, 3), "frame 3 pixels");
    check(cmv_frame_at(v, 3.0 / 24.0 - 1e-3, dst.data(), stride) == 2, "just before 3/24 -> frame 2");

    // Same frame again: same index, destination untouched.
    std::vector<uint8_t> marker(dst.size(), 0xAB);
    dst = marker;
    check(cmv_frame_at(v, 2.0 / 24.0 + 0.001, dst.data(), stride) == 2, "repeat returns the same index");
    check(dst == marker, "repeat leaves the destination untouched");

    // Seeking backwards rewinds and decodes forward again.
    check(cmv_frame_at(v, 7.5 / 24.0, dst.data(), stride) == 7, "forward to 7");
    check(is_frame(dst, stride, 7), "frame 7 pixels");
    check(cmv_frame_at(v, 1.5 / 24.0, dst.data(), stride) == 1, "back to 1");
    check(is_frame(dst, stride, 1), "frame 1 pixels after seeking back");

    // Clamping.
    check(cmv_frame_at(v, 100.0, dst.data(), stride) == kFrames - 1, "past the end -> last frame");
    check(is_frame(dst, stride, kFrames - 1), "last frame pixels");
    check(cmv_frame_at(v, -5.0, dst.data(), stride) == 0, "negative -> frame 0");
    check(is_frame(dst, stride, 0), "frame 0 pixels");
    check(cmv_frame_at(v, NAN, dst.data(), stride) == 0, "NaN -> frame 0");

    // Bad arguments.
    check(cmv_frame_at(v, 0.0, nullptr, stride) == CMV_ERR_ARG, "null destination");
    check(cmv_frame_at(v, 0.0, dst.data(), kW * 4 - 1) == CMV_ERR_ARG, "stride too small");
    check(std::strlen(cmv_last_error()) > 0, "stride error has text");
    check(cmv_frame_at(nullptr, 0.0, dst.data(), stride) == CMV_ERR_ARG, "null handle");

    // The handle copied the bytes: wiping the caller's buffer changes nothing.
    std::vector<uint8_t> scratch = clip;
    cmv_video* copy = cmv_open_memory(scratch.data(), static_cast<int64_t>(scratch.size()));
    check(copy != nullptr, "second handle opens");
    std::fill(scratch.begin(), scratch.end(), 0);
    std::vector<uint8_t> other(static_cast<size_t>(kW) * 4 * kH, 0);
    check(cmv_frame_at(copy, 9.5 / 24.0, other.data(), kW * 4) == 9, "copy decodes after the source was wiped");
    check(is_frame(other, kW * 4, 9), "copy frame 9 pixels");
    cmv_close(copy);

    cmv_close(v);
}

void test_rejects(const std::vector<uint8_t>& clip) {
    std::vector<uint8_t> garbage(4096);
    uint32_t s = 12345;
    for (auto& b : garbage) {
        s = s * 1664525u + 1013904223u;
        b = static_cast<uint8_t>(s >> 24);
    }
    check(cmv_open_memory(garbage.data(), static_cast<int64_t>(garbage.size())) == nullptr, "garbage rejected");
    check(std::strlen(cmv_last_error()) > 0, "garbage error has text");

    const uint8_t one = 0;
    check(cmv_open_memory(&one, 0) == nullptr, "empty rejected");
    check(cmv_open_memory(nullptr, 10) == nullptr, "null rejected");
    check(std::strlen(cmv_last_error()) > 0, "null error has text");

    // A header without any picture: the first pack + system header only.
    if (clip.size() > 64) {
        cmv_video* cut = cmv_open_memory(clip.data(), 40);
        check(cut == nullptr, "truncated stream without frames rejected");
        cmv_close(cut);
    }

    cmv_close(nullptr);  // NULL-safe
}

}  // namespace

int main() {
    check(cmv_abi_version() == CMV_ABI_VERSION, "abi version");
    check(CMV_ABI_VERSION == 1, "abi 1");

    const std::vector<uint8_t> clip = read_file(CENDA_VIDEO_FIXTURES "/grey12_64x48_24fps.mpg");
    check(!clip.empty(), "fixture readable");
    if (!clip.empty()) {
        test_info_and_frames(clip);
        test_rejects(clip);
    }

    if (failures != 0) {
        std::fprintf(stderr, "video: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("video: ok\n");
    return 0;
}
