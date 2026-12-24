package com.openmason.engine.voxel.terrain.frozen;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import org.joml.Matrix4fc;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

import static com.openmason.engine.voxel.terrain.frozen.MmsGpuCuller.*;

/**
 * The hierarchical depth (Hi-Z) pyramid {@link MmsGpuCuller}'s occlusion test reads: the FFM binding of the native one
 * ({@code mason/cull.h}, {@code mcl_pyramid_*}). One buffer of floats holds a viewport's depth halved again and again
 * down to 1 x 1 - level 0 is half the resolution, each texel the FARTHEST depth it covers - built on the GPU from a
 * depth texture or a framebuffer's depth, without a pixel crossing to the CPU. The depth must be single-sampled and in
 * GL's default convention; the matrix passed along must be the render-space one it was drawn with.
 *
 * <p>The static methods are the kernels' rules on the CPU. GL thread only, except those.
 */
public final class MmsHiZPyramid implements AutoCloseable {

    /** Texture unit the depth is read on (saved and restored). */
    static final int SEED_UNIT = 15;

    private static final MethodHandle CREATE = API.function("mcl_pyramid_create", FunctionDescriptor.of(ADDR));
    private static final MethodHandle DESTROY = API.function("mcl_pyramid_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle FRAMEBUFFER = API.function("mcl_pyramid_framebuffer",
        FunctionDescriptor.of(I32, ADDR, I32, I32, I32, I32, I32, ADDR));
    private static final MethodHandle TEXTURE = API.function("mcl_pyramid_texture",
        FunctionDescriptor.of(I32, ADDR, I32, I32, I32, ADDR));
    private static final MethodHandle INFO = API.function("mcl_pyramid_info", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle LEVEL_COUNT = API.function("mcl_level_count", FunctionDescriptor.of(I32, I32, I32));
    private static final MethodHandle LEVEL_EDGE = API.function("mcl_level_edge", FunctionDescriptor.of(I32, I32, I32));
    private static final MethodHandle LEVEL_OFFSET = API.function("mcl_level_offset",
        FunctionDescriptor.of(I64, I32, I32, I32));
    private static final MethodHandle REDUCE = API.function("mcl_reduce", FunctionDescriptor.of(I32, ADDR, I32, I32, ADDR));
    private static final MethodHandle OCCLUDED = API.function("mcl_occluded",
        FunctionDescriptor.of(I32, ADDR, I32, I32, ADDR, ADDR, ADDR, ADDR));
    private static final MethodHandle DEPTH_FORMAT = API.function("mcl_depth_format",
        FunctionDescriptor.of(I32, I32, I32, I32));

    private final boolean owned;
    private MemorySegment ptr;

    /** A culler's own pyramid: valid as long as the culler. */
    MmsHiZPyramid(MemorySegment borrowed) {
        ptr = borrowed;
        owned = false;
    }

    /** @throws IllegalStateException when the driver refuses its kernels */
    MmsHiZPyramid() {
        API.require();
        CendaRender.requireGl();
        try {
            ptr = (MemorySegment) CREATE.invokeExact();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
        owned = true;
    }

    /**
     * Builds the pyramid from the depth of {@code framebuffer} (0 = the default one) inside {@code (x, y, w, h)}. The
     * depth is copied on the GPU first; {@link #captureTexture} saves that.
     */
    public void captureFramebuffer(int framebuffer, int x, int y, int w, int h, Matrix4fc renderViewProj) {
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment matrix = scratch.allocate(F32, 16);
            put(matrix, renderViewProj);
            check((int) FRAMEBUFFER.invokeExact(live(), framebuffer, x, y, w, h, matrix));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Builds the pyramid from a depth texture of any depth format, at least {@code w x h} large. */
    public void captureTexture(int depthTexture, int w, int h, Matrix4fc renderViewProj) {
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment matrix = scratch.allocate(F32, 16);
            put(matrix, renderViewProj);
            check((int) TEXTURE.invokeExact(live(), depthTexture, w, h, matrix));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** True when built and not invalidated since (every camera pass starts by invalidating it). */
    public boolean isValid() {
        return ptr != null && info(0) != 0;
    }

    public int width() {
        return info(1);
    }

    public int height() {
        return info(2);
    }

    public int levels() {
        return info(3);
    }

    /** The storage buffer (GL id) holding the levels; 0 before the first capture. */
    public int bufferId() {
        return info(4);
    }

    /** Frees an own pyramid's GL objects; a culler's goes with its culler. */
    @Override
    public void close() {
        if (ptr == null) return;
        try {
            if (owned) DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            ptr = null;
        }
    }

    // ---- the kernels' rules on the CPU ----

    /** Levels for a {@code w x h} viewport: level 0 is half resolution, the last is 1 x 1. */
    public static int levelCount(int w, int h) {
        try {
            return (int) LEVEL_COUNT.invokeExact(w, h);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Edge of level {@code k} for a viewport edge of {@code pixels}. */
    public static int levelEdge(int pixels, int k) {
        try {
            return (int) LEVEL_EDGE.invokeExact(pixels, k);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Element offset of level {@code k} in the buffer. */
    public static long levelOffset(int w, int h, int k) {
        try {
            return (long) LEVEL_OFFSET.invokeExact(w, h, k);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Elements of a whole {@code w x h} pyramid. */
    public static long totalElements(int w, int h) {
        return levelOffset(w, h, levelCount(w, h));
    }

    /** The whole pyramid of a viewport's depth image ({@code w * h} floats, row 0 = bottom). */
    public static float[] reduce(float[] depth, int w, int h) {
        if (depth.length < (long) w * h) throw new IllegalArgumentException("the depth image is smaller than " + w + " x " + h);
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment in = scratch.allocateFrom(F32, depth), out = scratch.allocate(F32, totalElements(w, h));
            check((int) REDUCE.invokeExact(in, w, h, out));
            return out.toArray(F32);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * The second round's verdict: is the region-local box {@code [min, max]}, shifted by the region's render-space
     * origin, hidden behind {@code pyramid} ({@link #reduce}) of a {@code w x h} viewport drawn with {@code viewProj}?
     */
    public static boolean occluded(float[] pyramid, int w, int h, Matrix4fc viewProj,
                                   float ox, float oy, float oz,
                                   float minX, float minY, float minZ,
                                   float maxX, float maxY, float maxZ) {
        if (pyramid.length < totalElements(w, h)) throw new IllegalArgumentException("not a pyramid of " + w + " x " + h);
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment p = scratch.allocateFrom(F32, pyramid), m = scratch.allocate(F32, 16);
            put(m, viewProj);
            MemorySegment o = scratch.allocateFrom(F32, ox, oy, oz), min = scratch.allocateFrom(F32, minX, minY, minZ),
                max = scratch.allocateFrom(F32, maxX, maxY, maxZ);
            return (int) OCCLUDED.invokeExact(p, w, h, m, o, min, max) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The sized depth format with these bits (what a same-format copy must use). */
    static int depthFormat(int depthBits, boolean floatDepth, boolean stencil) {
        try {
            return (int) DEPTH_FORMAT.invokeExact(depthBits, floatDepth ? 1 : 0, stencil ? 1 : 0);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private int info(int field) {
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment out = scratch.allocate(I32, 5);
            check((int) INFO.invokeExact(live(), out));
            return out.getAtIndex(I32, field);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("Hi-Z pyramid is closed");
        return ptr;
    }
}
