package com.openmason.engine.voxel.terrain.frozen;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.compute.ComputeKernel;
import com.openmason.engine.voxel.mms.mmsCore.MmsUploadBufferPool;
import org.joml.Matrix4fc;
import org.joml.Vector3f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.ByteBuffer;

/**
 * GPU-driven culling of region meshes (GL 4.3+): the FFM binding of the engine's native culler
 * ({@code mason/cull.h}, {@code mcl_*}), which owns the kernels, the fenced command ring, the depth pyramid, each
 * region's visibility history and the counters. This class hands it a region's live meshes and binds the region's
 * vertex array for the draw; {@link MmsChunkRegion#appendVisible} is the same frustum test for contexts without
 * compute shaders.
 *
 * <p><b>Frustum pass</b> (all GL thread): {@link #beginPass} with six render-space planes ({@code a·x + b·y + c·z + d
 * >= 0} inside, JOML's {@code frustumPlane}), {@link #cull} per region, {@link #endCull}, {@link #draw} per region,
 * {@link #endDraw}.
 *
 * <p><b>Camera pass with Hi-Z occlusion</b>, two such rounds:
 * <ol>
 *   <li>{@link #beginEarlyPass}: draws the meshes the last camera pass found visible (a region without a usable history
 *       draws everything in the frustum);</li>
 *   <li>{@link #buildHiZ} or {@link #buildHiZFromTexture}: the depth that round left, as a pyramid of farthest
 *       depths;</li>
 *   <li>{@link #beginLatePass}: tests every mesh in the frustum against the pyramid and draws the visible ones the first
 *       round missed.</li>
 * </ol>
 * The last frame only decides what is drawn EARLY, never what is culled, so a camera move cannot open a hole. With Hi-Z
 * off ({@code -Dopenmason.hiz=off}, {@link #setHiZEnabled}, or a driver that refuses its kernels) the first round is a
 * plain frustum pass and the second draws nothing, so the same calls stay correct. Hosts hide a mesh with
 * {@link MmsRegionMeshHandle#setEnabled}.
 */
public final class MmsGpuCuller implements AutoCloseable {

    private static final Logger LOGGER = LoggerFactory.getLogger(MmsGpuCuller.class);

    /** {@code -Dopenmason.hiz=off} disables Hi-Z occlusion for every culler (the early/late calls stay valid). */
    public static final boolean HIZ_DEFAULT = !"off".equalsIgnoreCase(System.getProperty("openmason.hiz", "on"));

    /** Must equal {@code MCL_ABI_VERSION} in cull.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final NativeApi API = NativeApi.open("Mason GPU culling", "mcl_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mcl_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle CREATE = API.function("mcl_create", FunctionDescriptor.of(ADDR));
    private static final MethodHandle DESTROY = API.function("mcl_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle REGION_CREATE = API.function("mcl_region_create", FunctionDescriptor.of(ADDR));
    private static final MethodHandle REGION_DESTROY = API.function("mcl_region_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle REGION_INFO = API.function("mcl_region_info", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle SET_HIZ = API.function("mcl_set_hiz", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle HIZ = API.function("mcl_hiz", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle BEGIN_PASS = API.function("mcl_begin_pass", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle BEGIN_EARLY = API.function("mcl_begin_early", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle BEGIN_LATE = API.function("mcl_begin_late", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle BUILD_HIZ = API.function("mcl_build_hiz",
        FunctionDescriptor.of(I32, ADDR, I32, I32, I32, I32, I32, ADDR));
    private static final MethodHandle BUILD_HIZ_TEXTURE = API.function("mcl_build_hiz_texture",
        FunctionDescriptor.of(I32, ADDR, I32, I32, I32, ADDR));
    private static final MethodHandle CULL = API.function("mcl_cull",
        FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32, I32, ADDR));
    private static final MethodHandle END_CULL = API.function("mcl_end_cull", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle DRAW = API.function("mcl_draw", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
    private static final MethodHandle END_DRAW = API.function("mcl_end_draw", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle STATS = API.function("mcl_stats_of", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle COMMANDS = API.function("mcl_commands", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle GPU_BYTES = API.function("mcl_gpu_bytes", FunctionDescriptor.of(I64, ADDR));
    private static final MethodHandle PYRAMID = API.function("mcl_culler_pyramid", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle BOX_VISIBLE = API.function("mcl_box_visible",
        FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR));
    private static final MethodHandle KERNEL_SOURCE = API.function("mcl_kernel_source", FunctionDescriptor.of(ADDR, ADDR));

    /** Floats of a pass's six frustum planes. */
    private static final int PLANE_FLOATS = 24;

    /**
     * Hi-Z counters of one camera frame, read back without waiting and so typically 1-3 frames old. {@code tested} =
     * enabled in-frustum commands tested in the second round, {@code occluded} = of those, hidden by the pyramid;
     * {@code earlyDrawn} / {@code lateDrawn} = commands each round drew; {@code frame} = the culler's own count.
     */
    public record HiZStats(long frame, int earlyDrawn, int tested, int occluded, int lateDrawn) {
        public static final HiZStats NONE = new HiZStats(-1, 0, 0, 0, 0);
    }

    private final Arena arena = Arena.ofConfined();
    private final MemorySegment planes = arena.allocate(F32, PLANE_FLOATS);
    private final MemorySegment matrix = arena.allocate(F32, 16);
    private final MemorySegment origin = arena.allocate(F32, 3);
    private final MemorySegment stats = arena.allocate(24, 8);
    private final MemorySegment counts = arena.allocate(I32, 2);
    private final Vector3f regionOrigin = new Vector3f();
    private MemorySegment ptr;
    private MmsHiZPyramid pyramid;
    private HiZStats lastStats = HiZStats.NONE;
    private long trackedBytes;
    private boolean hizWanted;

    /** Whether the current context can cull on the GPU. */
    public static boolean isSupported() {
        return API.available() && ComputeKernel.isSupported();
    }

    /** @throws IllegalStateException when the driver refuses the frustum kernel */
    public MmsGpuCuller() {
        API.require();
        CendaRender.requireGl();
        try {
            ptr = (MemorySegment) CREATE.invokeExact();
            if (ptr.equals(MemorySegment.NULL)) {
                String why = lastError();
                arena.close();
                throw new IllegalStateException(why);
            }
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        setHiZEnabled(HIZ_DEFAULT);
        trackMemory();
    }

    /** Whether Hi-Z occlusion runs (default {@link #HIZ_DEFAULT}; false after its kernels failed to build). */
    public boolean isHiZEnabled() {
        try {
            return (int) HIZ.invokeExact(live()) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Enables/disables Hi-Z; takes effect at the next {@link #beginEarlyPass}. */
    public void setHiZEnabled(boolean enabled) {
        hizWanted = enabled;
        try {
            check((int) SET_HIZ.invokeExact(live(), enabled ? 1 : 0));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Starts a frustum pass. The host's bound program is put back by {@link #endCull}. */
    public void beginPass(float[] renderPlanes) {
        MemorySegment.copy(renderPlanes, 0, planes, F32, 0, PLANE_FLOATS);
        try {
            check((int) BEGIN_PASS.invokeExact(live(), planes));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** First round of a camera pass: what was visible last frame. */
    public void beginEarlyPass(float[] renderPlanes) {
        MemorySegment.copy(renderPlanes, 0, planes, F32, 0, PLANE_FLOATS);
        try {
            check((int) BEGIN_EARLY.invokeExact(live(), planes));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (hizWanted && !isHiZEnabled()) {
            hizWanted = false; // said once
            LOGGER.error("[MmsGpuCuller] Hi-Z kernels failed to build; frustum culling only from now on: {}", lastError());
        }
    }

    /**
     * Builds the pyramid from the depth the first round drew into {@code framebuffer} (0 = the default one) inside the
     * viewport {@code (x, y, w, h)}; {@code renderViewProj} is the render-space {@code projection * view} the planes
     * came from. Call between that round's {@link #endDraw()} and {@link #beginLatePass()}.
     */
    public void buildHiZ(int framebuffer, int x, int y, int w, int h, Matrix4fc renderViewProj) {
        put(matrix, renderViewProj);
        try {
            check((int) BUILD_HIZ.invokeExact(live(), framebuffer, x, y, w, h, matrix));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** {@link #buildHiZ} straight from a single-sampled {@code w x h} depth texture: no copy, so cheaper. */
    public void buildHiZFromTexture(int depthTexture, int w, int h, Matrix4fc renderViewProj) {
        put(matrix, renderViewProj);
        try {
            check((int) BUILD_HIZ_TEXTURE.invokeExact(live(), depthTexture, w, h, matrix));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Second round, over the same regions and planes. Without a pyramid nothing counts as occluded; with Hi-Z off
     * {@link #cull} returns 0 for every region (the first round drew everything).
     */
    public void beginLatePass() {
        try {
            check((int) BEGIN_LATE.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Culls one region's live meshes on the GPU. Returns the commands its {@link #draw} will submit. */
    public int cull(MmsChunkRegion region) {
        int count = region.gpuCommandCount();
        if (count == 0) return 0;
        ByteBuffer meshes = MmsUploadBufferPool.acquire(count * MmsChunkRegion.GPU_META_STRIDE);
        region.writeGpuCullMeta(meshes);
        meshes.flip();
        region.renderOrigin(regionOrigin);
        origin.setAtIndex(F32, 0, regionOrigin.x);
        origin.setAtIndex(F32, 1, regionOrigin.y);
        origin.setAtIndex(F32, 2, regionOrigin.z);
        try {
            return check((int) CULL.invokeExact(live(), region.cullState(), MemorySegment.ofBuffer(meshes), count,
                region.meshListVersion, origin));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Ends the culls of a round: the host's program is bound again and the commands may be drawn. */
    public void endCull() {
        try {
            check((int) END_CULL.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Draws one culled region with a single indirect multi-draw. The host owns shader and state. */
    public void draw(MmsChunkRegion region) {
        if (region.gpuCommandCount() == 0) return;
        region.bind();
        try {
            check((int) DRAW.invokeExact(live(), region.cullState(), region.indexType()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Ends the draws of a round. */
    public void endDraw() {
        try {
            check((int) END_DRAW.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        trackMemory();
    }

    /** The latest Hi-Z counters the GPU has sent back ({@link HiZStats#NONE} before any). */
    public HiZStats hizStats() {
        try {
            check((int) STATS.invokeExact(live(), stats));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        long frame = stats.get(I64, 0);
        if (frame != lastStats.frame) {
            lastStats = new HiZStats(frame, stats.get(I32, 8), stats.get(I32, 12), stats.get(I32, 16), stats.get(I32, 20));
        }
        return lastStats;
    }

    /** Commands the last camera pass dispatched in its first round (CPU side, this frame). */
    public int lastEarlyCommands() {
        return commands(0);
    }

    /** Commands the last camera pass dispatched in its second round. */
    public int lastLateCommands() {
        return commands(1);
    }

    /** The pyramid the second round reads; null until Hi-Z first runs. */
    public MmsHiZPyramid pyramid() {
        if (pyramid == null) {
            try {
                MemorySegment own = (MemorySegment) PYRAMID.invokeExact(live());
                if (!own.equals(MemorySegment.NULL)) pyramid = new MmsHiZPyramid(own);
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }
        return pyramid;
    }

    /**
     * The kernels' frustum test on the CPU: is any of the region-local box {@code [min, max]}, shifted by the region's
     * render-space origin, on the inside of all six planes?
     */
    public static boolean aabbVisible(float[] planes, float ox, float oy, float oz,
                                      float minX, float minY, float minZ,
                                      float maxX, float maxY, float maxZ) {
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment p = scratch.allocateFrom(F32, planes), o = scratch.allocateFrom(F32, ox, oy, oz),
                min = scratch.allocateFrom(F32, minX, minY, minZ), max = scratch.allocateFrom(F32, maxX, maxY, maxZ);
            return (int) BOX_VISIBLE.invokeExact(p, o, min, max) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The GLSL of a culling kernel: {@code frustum}, {@code early}, {@code late}, {@code reduce} or {@code seed}. */
    static String kernelSource(String name) {
        API.require();
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(name);
            return NativeApi.text((MemorySegment) KERNEL_SOURCE.invokeExact(cName));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    @Override
    public void close() {
        if (ptr == null) return;
        try {
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            ptr = null;
            if (pyramid != null) pyramid.close();
            GpuMemoryTracker.getInstance().untrack(GpuMemoryTracker.Category.CHUNK_MESH, trackedBytes);
            trackedBytes = 0;
            arena.close();
        }
    }

    // ---- what a region keeps for the culler (MmsChunkRegion.cullState) ----

    static MemorySegment createRegionState() {
        API.require();
        try {
            return (MemorySegment) REGION_CREATE.invokeExact();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Deletes the region's history buffer too: GL context current. */
    static void destroyRegionState(MemorySegment state) {
        try {
            REGION_DESTROY.invokeExact(state);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** {GL buffer and byte offset of the region's last commands, GL buffer of its history} (tests). */
    static long[] regionInfo(MmsChunkRegion region) {
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment out = scratch.allocate(I64, 3);
            check((int) REGION_INFO.invokeExact(region.cullState(), out));
            return out.toArray(I64);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private int commands(int round) {
        try {
            check((int) COMMANDS.invokeExact(live(), counts));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        return counts.getAtIndex(I32, round);
    }

    private void trackMemory() {
        long now;
        try {
            now = (long) GPU_BYTES.invokeExact(live());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (now == trackedBytes) return;
        GpuMemoryTracker tracker = GpuMemoryTracker.getInstance();
        tracker.untrack(GpuMemoryTracker.Category.CHUNK_MESH, trackedBytes);
        tracker.track(GpuMemoryTracker.Category.CHUNK_MESH, now);
        trackedBytes = now;
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("the GPU culler is closed");
        return ptr;
    }

    /** Column-major, as GL takes it. */
    static void put(MemorySegment out, Matrix4fc m) {
        for (int c = 0; c < 4; c++) {
            for (int r = 0; r < 4; r++) out.setAtIndex(F32, c * 4L + r, m.get(c, r));
        }
    }

    static int check(int result) {
        if (result < 0) throw new IllegalStateException(lastError());
        return result;
    }

    static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            return "unknown error";
        }
    }
}
