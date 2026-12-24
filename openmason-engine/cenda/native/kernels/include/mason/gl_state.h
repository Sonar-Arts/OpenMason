/* Mason GL state guard (mgs_*, OpenMason #145): native passes and the host share one GL context, so what a
 * pass leaves changed is seen by whatever draws next. Every native pass declares what it leaves; with the
 * guard on, each one's state is read back at both ends and what it changed beyond that is reported.
 * Consumed by Java via FFM (com.openmason.engine.rendering.gl.GlStateGuard).
 *
 * What is compared: program, vertex array, framebuffers, viewport, scissor, depth, blending, culling,
 * polygon offset, colour mask, unpack alignment, the buffer bindings (generic and the first indexed ones)
 * and, for texture units 0 .. 47, the bound textures and SAMPLER OBJECTS. A pass that calls another one is
 * checked as a whole and so is the one it calls. One the host draws inside of (water, point shadows) is
 * checked from its begin to its end for what is its own; what such draws bind is the host's.
 *
 * The frame graph's own guard (mfg_guard, mason/frame.h) is the same idea for the HOST's passes, against the
 * graph's baseline.
 *
 * Contract notes: a debug aid - reading GL back stalls the driver's thread; off, a pass pays one branch.
 * GL thread only. Lives in libcenda_kernels with its OWN handshake (mgs_abi_version).
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MGS_ABI_VERSION 1

int32_t mgs_abi_version(void);

/* On (non-zero) or off (at first), from the next pass. */
int32_t mgs_guard(int32_t on);

/* Passes checked since the library loaded. */
int64_t mgs_checked(void);

/* What passes left changed since the last call, one line per pass: "terrain camera: blending on; sampler 3 on
 * unit 1". "" when nothing. Findings nobody takes stop piling up at 64 KiB. Valid until the next call. */
const char* mgs_report(void);

#ifdef __cplusplus
}
#endif
