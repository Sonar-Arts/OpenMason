// Cenda video decoder (cmv_*): see include/cenda/video.h for the contract.
//
// One handle = one pl_mpeg decoder over the handle's own copy of the clip. The decoder only
// moves forward; a request for an earlier frame rewinds it to the start and decodes forward
// again. The frame pl_mpeg returned last stays valid until the next decode call, so the
// handle can convert it again without decoding anything.

#include "cenda/video.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <vector>

// pl_mpeg's header uses size_t / FILE / uint8_t without including their headers: they come first.
#include "pl_mpeg.h"

namespace {

thread_local std::string t_error;

void set_error(const char* text) { t_error = text; }

// How far into the stream plm_probe looks for streams when the system header names none.
constexpr size_t kProbeBytes = 512 * 1024;

}  // namespace

struct cmv_video {
    std::vector<uint8_t> bytes;  // owned copy; pl_mpeg reads it in place
    plm_t* plm = nullptr;
    int32_t width = 0;
    int32_t height = 0;
    double fps = 0.0;
    int32_t frame_count = 0;
    int64_t held = -1;          // index of the frame the decoder returned last (-1 = at the start)
    plm_frame_t* frame = nullptr;  // that frame, valid until the next decode
    int64_t written = -1;       // index last converted into a caller's buffer

    ~cmv_video() {
        if (plm != nullptr) plm_destroy(plm);
    }

    void rewind() {
        plm_rewind(plm);
        held = -1;
        frame = nullptr;
    }
};

extern "C" {

int32_t cmv_abi_version(void) { return CMV_ABI_VERSION; }

const char* cmv_last_error(void) { return t_error.c_str(); }

cmv_video* cmv_open_memory(const uint8_t* data, int64_t length) {
    t_error.clear();
    if (data == nullptr || length <= 0) {
        set_error("no bytes");
        return nullptr;
    }
    if (static_cast<uint64_t>(length) > std::numeric_limits<size_t>::max()) {
        set_error("clip too large for this platform");
        return nullptr;
    }
    cmv_video* v = nullptr;
    try {
        v = new cmv_video();
        v->bytes.assign(data, data + length);
    } catch (const std::bad_alloc&) {
        delete v;
        set_error("out of memory copying the clip");
        return nullptr;
    }

    v->plm = plm_create_with_memory(v->bytes.data(), v->bytes.size(), 0);
    if (v->plm == nullptr) {
        delete v;
        set_error("out of memory creating the decoder");
        return nullptr;
    }
    if (plm_get_num_video_streams(v->plm) <= 0) {
        // Some muxers write no (or a wrong) system header: look at the packets themselves.
        plm_probe(v->plm, std::min(kProbeBytes, v->bytes.size()));
    }
    if (plm_get_num_video_streams(v->plm) <= 0) {
        delete v;
        set_error("not an MPEG-1 program stream with a video stream");
        return nullptr;
    }
    plm_set_audio_enabled(v->plm, 0);  // video only: the host plays the soundtrack itself
    plm_set_loop(v->plm, 0);

    v->width = plm_get_width(v->plm);
    v->height = plm_get_height(v->plm);
    v->fps = plm_get_framerate(v->plm);
    if (v->width <= 0 || v->height <= 0 || !(v->fps > 0.0)) {
        delete v;
        set_error("no MPEG-1 video sequence header (size / frame rate) in the stream");
        return nullptr;
    }

    // Count the frames once so the frame count (and the duration) is exact.
    int64_t frames = 0;
    while (plm_decode_video(v->plm) != nullptr) {
        ++frames;
        if (frames > std::numeric_limits<int32_t>::max()) {
            delete v;
            set_error("too many frames");
            return nullptr;
        }
    }
    if (frames == 0) {
        delete v;
        set_error("the video stream has no decodable frame");
        return nullptr;
    }
    v->frame_count = static_cast<int32_t>(frames);
    v->rewind();
    return v;
}

int32_t cmv_info(const cmv_video* v, int32_t* width, int32_t* height, double* fps, double* duration_seconds,
                 int32_t* frame_count) {
    if (v == nullptr) {
        set_error("null video");
        return CMV_ERR_ARG;
    }
    if (width != nullptr) *width = v->width;
    if (height != nullptr) *height = v->height;
    if (fps != nullptr) *fps = v->fps;
    if (duration_seconds != nullptr) *duration_seconds = static_cast<double>(v->frame_count) / v->fps;
    if (frame_count != nullptr) *frame_count = v->frame_count;
    return CMV_OK;
}

int64_t cmv_frame_at(cmv_video* v, double seconds, uint8_t* dst_rgba, int32_t dst_stride) {
    if (v == nullptr || dst_rgba == nullptr) {
        set_error("null video or destination");
        return CMV_ERR_ARG;
    }
    if (static_cast<int64_t>(dst_stride) < static_cast<int64_t>(v->width) * 4) {
        set_error("destination stride is smaller than width * 4");
        return CMV_ERR_ARG;
    }

    const int64_t last = static_cast<int64_t>(v->frame_count) - 1;
    int64_t target = 0;
    if (seconds > 0.0) {  // also false for NaN: frame 0
        const double index = std::floor(seconds * v->fps + 1e-6);
        target = index >= static_cast<double>(last) ? last : static_cast<int64_t>(index);
    }

    if (target < v->held) v->rewind();
    while (v->held < target) {
        plm_frame_t* f = plm_decode_video(v->plm);
        if (f == nullptr) {
            // Every frame was decoded once at open, so this is a decoder fault. Start over next time.
            v->rewind();
            v->written = -1;
            set_error("a frame counted at open could not be decoded");
            return CMV_ERR_DECODE;
        }
        v->frame = f;
        ++v->held;
    }

    if (target != v->written) {
        if (v->frame == nullptr) {
            set_error("no decoded frame");
            return CMV_ERR_DECODE;
        }
        plm_frame_to_rgba(v->frame, dst_rgba, dst_stride);  // leaves alpha untouched
        for (int32_t y = 0; y < v->height; ++y) {
            uint8_t* row = dst_rgba + static_cast<ptrdiff_t>(y) * dst_stride;
            for (int32_t x = 0; x < v->width; ++x) row[x * 4 + 3] = 255;
        }
        v->written = target;
    }
    return target;
}

void cmv_close(cmv_video* v) { delete v; }

}  // extern "C"
