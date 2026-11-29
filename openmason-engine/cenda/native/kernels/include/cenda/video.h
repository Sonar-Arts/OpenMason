/* Cenda video — a small MPEG-1 video decoder behind a C ABI, consumed by Java via FFM
 * (com.openmason.engine.video.CendaVideo). Made for pre-rendered clips such as a game's
 * startup intro.
 *
 * pl_mpeg (MIT, phoboslab/pl_mpeg, pinned in native/kernels/CMakeLists.txt) does the demuxing
 * and decoding. Only MPEG-1 video in an MPEG-1 program stream (.mpg, ffmpeg `-f mpeg
 * -c:v mpeg1video`) is accepted. Audio streams in the file are ignored: the host plays the
 * soundtrack separately (through the audio engine, ca_*).
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (cmv_abi_version).
 *  - Ownership: cmv_open_memory COPIES the bytes; the caller may free its buffer at once.
 *    The handle owns the copy and the decoder until cmv_close.
 *  - Threading: there are no internal threads. One handle is used by one thread at a time
 *    (calls on the same handle must not overlap); different handles are independent.
 *  - Errors: functions returning a pointer return NULL on failure, functions returning an
 *    integer return a negative CMV_ERR_* code. cmv_last_error then describes the failure.
 *  - Units: time in seconds (double), sizes in pixels, strides in bytes. Frame i is shown from
 *    i / fps to (i + 1) / fps.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CMV_ABI_VERSION 1

typedef struct cmv_video cmv_video;

enum {
    CMV_OK = 0,
    CMV_ERR_ARG = -1,    /* bad argument (null handle, null destination, stride too small) */
    CMV_ERR_FORMAT = -2, /* the bytes are not an MPEG-1 program stream with a decodable video stream */
    CMV_ERR_ALLOC = -3,  /* out of memory */
    CMV_ERR_DECODE = -4  /* a frame that was counted at open could not be decoded */
};

/* CMV_ABI_VERSION of the loaded library. */
int32_t cmv_abi_version(void);

/* Text of the last failure on THIS thread ("" if none). Valid until the next cmv_ call on
 * this thread. */
const char* cmv_last_error(void);

/* Opens a clip from memory. The bytes are copied. The frames are counted once here (the whole
 * clip is decoded through, then rewound), so cmv_info's frame count is exact. That pass costs
 * about one decode per frame (a 17 s 1080p clip: ~0.75 s), so open long clips off the frame
 * thread; the handle may then move to the thread that plays it.
 * Returns NULL (and sets cmv_last_error) when the data is not an MPEG-1 program stream, has
 * no video stream, has no decodable frame, or memory runs out. */
cmv_video* cmv_open_memory(const uint8_t* data, int64_t length);

/* Size, frame rate (frames per second), duration (= frame_count / fps, seconds) and the exact
 * frame count. Any output pointer may be NULL. Returns CMV_OK or CMV_ERR_ARG (null handle). */
int32_t cmv_info(const cmv_video* v, int32_t* width, int32_t* height, double* fps, double* duration_seconds,
                 int32_t* frame_count);

/* Decodes the frame showing at `seconds`: index = floor(seconds * fps + 1e-6), clamped to
 * [0, frame_count - 1] (negative times give frame 0, times past the end the last frame).
 * Decodes forward from the current position; a target before the frame the decoder holds
 * rewinds to the start first (MPEG-1 seeks are only exact by decoding from the start or an
 * intra frame), so play forward for speed.
 * Writes the frame as RGBA8 (alpha 255, rows `dst_stride` bytes apart, width * height pixels)
 * into dst_rgba ONLY when the index differs from the frame this handle last wrote (the first
 * call always writes); on an unchanged index dst_rgba is not touched, so keep passing the same
 * buffer. dst_stride must be >= width * 4.
 * Returns the frame index (>= 0), or CMV_ERR_ARG / CMV_ERR_DECODE. */
int64_t cmv_frame_at(cmv_video* v, double seconds, uint8_t* dst_rgba, int32_t dst_stride);

/* Frees the handle, its copy of the bytes and the decoder. NULL is ignored. */
void cmv_close(cmv_video* v);

#ifdef __cplusplus
}
#endif
