package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.compute.ComputeKernel;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import org.joml.Matrix4f;
import org.joml.Vector4f;
import org.lwjgl.system.MemoryUtil;

import java.nio.ByteBuffer;
import java.util.Arrays;

import static org.lwjgl.opengl.GL43C.*;

/**
 * The FX graph's GPU backend, runtime side (OM #100): simulates a {@link ParticleSystem}'s
 * {@link ParticleEffect.Simulation#GPU GPU effects} in the native engine's compute kernels
 * ({@link ParticleGpuCodegen}, {@link ComputeKernel}), and draws them through the same instance renderer as the CPU particles. Created by
 * {@link ParticleRenderer#prepare} for a system running GPU effects; requires OpenGL 4.3 ({@link #isSupported()}).
 *
 * <h2>Per effect: a pool</h2>
 * Fixed capacity ({@code maxLive} rounded up to a power of two): particle state, a free-slot stack, two alive lists,
 * counters, indirect commands, an inbox for sub-emitter children, the pool's own vertex records and a growable event
 * ring. Sub-emitter targets get pools with their parents; parents are stepped first, so children are born in the same
 * frame, entirely on the GPU. Nothing is read back synchronously: dispatch sizes and draw counts are indirect, and
 * counters, events and per-owner live counts travel back through rings of staging buffers and fences.
 *
 * <h2>One sort for everything</h2>
 * When anything alpha-blended is in play (a GPU pool that is not purely additive, or a sorted CPU batch alongside GPU
 * pools), the frame is <em>merged</em>: the CPU batch's records and every pool's records go into one shared buffer
 * with back-to-front keys, one bitonic sort orders them all, and two indirect draws (far / near side of the split
 * plane) replace every separate draw. Otherwise each pool draws its own records, unsorted.
 *
 * <h2>Collision</h2>
 * {@link #setCollisionVolume} (voxel solid heights around the action, e.g. sampled from the host's
 * {@link ParticleCollider}) gives GPU particles the CPU collider's behaviour — walls, floors, partial blocks; without
 * one, {@link #setHeightField} is solid ground below its heights.
 *
 * <p>Random numbers differ from the CPU backend (a per-particle PCG stream), so the two match statistically. Render
 * thread only; no heap allocation per frame once pools and buffers have grown to their load.
 */
public final class ParticleGpuBackend implements AutoCloseable {

    /** Frames between the GPU writing counters/events and the CPU reading them. */
    static final int READBACK_SLOTS = 3;

    private static final int BARRIER = GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT;

    /** True where OpenGL 4.3 compute is available on the current context. */
    public static boolean isSupported() {
        return ComputeKernel.isSupported();
    }

    private final ParticleSystem system;
    private final ParticleGpuQueue queue;
    private Pool[] byEffect = new Pool[8];
    private Pool[] pools = new Pool[4];
    private int poolCount;
    /** Pools in stepping order: every parent before its sub-emitter targets. */
    private Pool[] order = new Pool[4];
    private boolean orderDirty;

    // ---- per-frame scratch ----
    private int[] perEffect = new int[8];
    private final Matrix4f viewProjection = new Matrix4f();
    private final Vector4f plane = new Vector4f();
    private final float[] planes = new float[24];
    private double anchorX, anchorY, anchorZ;
    private boolean anchored;
    private boolean drawBarrierPending;
    private long frameId;
    private boolean merged;

    // ---- shared buffers ----
    private final int dummy;
    private int heightBuffer;
    private long heightBytes;
    private double fieldX0, fieldZ0;
    private float fieldCell;
    private int fieldW, fieldD;
    private boolean fieldOn;
    private int volumeBuffer;
    private long volumeBytes;
    private int volX0, volY0, volZ0, volSx, volSy, volSz;
    private boolean volumeOn;
    private int ownerLive;
    private int ownerCap;

    // ---- the merged sort ----
    private final ComputeKernel mergedBegin, cpuKeys, sortPad, sortLocal, sortGlobal, gather, mergedDraw;
    private int blend, mkeys, mvals, drawVerts;
    private final int mctl, margs;
    private int mergedCap;
    private int sortSize = ParticleGpuCodegen.SORT_BLOCK;
    private int lastMerged, lastMergedBehind, lastCpuMerged;

    // ---- backend readback (merged counters + per-owner live counts) ----
    private final int[] staging = new int[READBACK_SLOTS];
    private final long[] fence = new long[READBACK_SLOTS];
    private final long[] fenceFrame = new long[READBACK_SLOTS];
    private final int[] fenceCpu = new int[READBACK_SLOTS];
    private long stagingBytes;
    private int slot;
    private ByteBuffer readBuf;

    // ---- stats ----
    private long trackedBytes;
    private boolean closed;

    ParticleGpuBackend(ParticleSystem system) {
        if (!system.gpuEnabled()) {
            throw new IllegalArgumentException("the particle system runs no GPU effects");
        }
        if (!isSupported()) {
            throw new IllegalStateException("GPU particles need OpenGL 4.3 compute shaders");
        }
        this.system = system;
        this.queue = system.gpuQueue();
        dummy = buffer(16);
        heightBuffer = buffer(16);
        heightBytes = 16;
        volumeBuffer = buffer(16);
        volumeBytes = 16;
        ownerCap = 256;
        ownerLive = buffer(ownerCap * 4L);
        clear(ownerLive);
        mergedBegin = merged("merged_begin");
        cpuKeys = merged("cpu_keys");
        sortPad = merged("sort_pad");
        sortLocal = merged("sort_local");
        sortGlobal = merged("sort_global");
        gather = merged("gather");
        mergedDraw = merged("merged_draw");
        mctl = buffer(ParticleGpuCodegen.M_SIZE * 4L);
        margs = buffer(ParticleGpuCodegen.MA_SIZE * 4L);
        growMerged(ParticleGpuCodegen.SORT_BLOCK);
        growStaging();
    }

    public ParticleSystem system() {
        return system;
    }

    // ------------------------------------------------------------------------------------------------
    // Host collision data
    // ------------------------------------------------------------------------------------------------

    /**
     * Solid heights (0..1 of each unit cell, its bottom slab blocking, as {@link ParticleCollider#solidHeight}) for a
     * {@code sx × sy × sz} block of cells whose minimum corner is world cell {@code (x0, y0, z0)}: GPU particles then
     * collide exactly like CPU ones (walls, floors, snow layers, stair treads). {@code heights} holds one byte per
     * cell ({@code round(h × 255)}), x fastest, then z, then y. Copied now; call again when the area or terrain
     * changes. Cells outside the volume are air.
     */
    public void setCollisionVolume(int x0, int y0, int z0, int sx, int sy, int sz, byte[] heights) {
        long cells = (long) sx * sy * sz;
        if (sx <= 0 || sy <= 0 || sz <= 0 || cells > (1L << 26) || heights.length < cells) {
            throw new IllegalArgumentException("collision volume " + sx + "x" + sy + "x" + sz + " needs " + cells
                    + " heights (at most 2^26 cells)");
        }
        long bytes = (cells + 3) & ~3L;
        if (bytes > volumeBytes) {
            volumeBuffer = replace(volumeBuffer, volumeBytes, bytes);
            volumeBytes = bytes;
        }
        ByteBuffer data = MemoryUtil.memAlloc((int) bytes);
        try {
            data.put(heights, 0, (int) cells);
            while (data.hasRemaining()) {
                data.put((byte) 0);
            }
            data.flip();
            upload(volumeBuffer, data);
        } finally {
            MemoryUtil.memFree(data);
        }
        volX0 = x0;
        volY0 = y0;
        volZ0 = z0;
        volSx = sx;
        volSy = sy;
        volSz = sz;
        volumeOn = true;
    }

    /** {@link #setCollisionVolume} sampled from a collider (the host's own collision rule) over the given cells. */
    public void setCollisionVolume(int x0, int y0, int z0, int sx, int sy, int sz, ParticleCollider collider) {
        byte[] heights = new byte[sx * sy * sz];
        int i = 0;
        for (int y = 0; y < sy; y++) {
            for (int z = 0; z < sz; z++) {
                for (int x = 0; x < sx; x++) {
                    float h = collider.solidHeight(x0 + x, y0 + y, z0 + z);
                    heights[i++] = (byte) Math.round(Math.min(1f, Math.max(0f, h)) * 255f);
                }
            }
        }
        setCollisionVolume(x0, y0, z0, sx, sy, sz, heights);
    }

    /** GPU particles stop colliding with the volume. */
    public void clearCollisionVolume() {
        volumeOn = false;
    }

    /**
     * Ground for colliding GPU effects without a {@link #setCollisionVolume volume}: a {@code width × depth} grid of
     * surface heights (world Y, row-major in z), cell (0, 0) at world {@code (x0, z0)}, cells {@code cell} blocks
     * wide; solid below the heights. Particles outside the grid never collide. Copied now.
     */
    public void setHeightField(double x0, double z0, float cell, int width, int depth, float[] heights) {
        if (width <= 0 || depth <= 0 || !(cell > 0f) || heights.length < width * depth) {
            throw new IllegalArgumentException("height field " + width + "x" + depth + " needs " + width * depth
                    + " heights and a positive cell size");
        }
        long bytes = (long) width * depth * 4;
        if (bytes > heightBytes) {
            heightBuffer = replace(heightBuffer, heightBytes, bytes);
            heightBytes = bytes;
        }
        ByteBuffer data = MemoryUtil.memAlloc((int) bytes);
        try {
            data.asFloatBuffer().put(heights, 0, width * depth);
            upload(heightBuffer, data);
        } finally {
            MemoryUtil.memFree(data);
        }
        fieldX0 = x0;
        fieldZ0 = z0;
        fieldCell = cell;
        fieldW = width;
        fieldD = depth;
        fieldOn = true;
    }

    /** GPU particles stop colliding with the height field. */
    public void clearHeightField() {
        fieldOn = false;
    }

    // ------------------------------------------------------------------------------------------------
    // Frame
    // ------------------------------------------------------------------------------------------------

    /**
     * Reads back finished frames, then steps every pool and, in merged mode, sorts the alpha-blended particles of the
     * whole system. {@code cpuBuffer} holds the CPU batch's {@code cpuCount} records from byte {@code cpuOffset}
     * ({@code cpuSorted}: they needed sorting); in merged mode they join the sort and the caller draws nothing itself.
     */
    void step(ParticleFrame frame, int cpuBuffer, long cpuOffset, int cpuCount, boolean cpuSorted) {
        if (closed) {
            return;
        }
        frameId++;
        double ax = system.anchorX(), ay = system.anchorY(), az = system.anchorZ();
        readbackShared();
        for (int k = 0; k < poolCount; k++) {
            pools[k].readback(ax, ay, az);
        }
        float shiftX = 0f, shiftY = 0f, shiftZ = 0f;
        if (anchored) {
            shiftX = (float) (anchorX - ax);
            shiftY = (float) (anchorY - ay);
            shiftZ = (float) (anchorZ - az);
        }
        anchorX = ax;
        anchorY = ay;
        anchorZ = az;
        anchored = true;
        float dt = queue.pendingDt;
        queue.pendingDt = 0f;
        queue.idleUpdates = 0;
        boolean clear = queue.clearRequested;
        queue.clearRequested = false;

        CompiledEffect[] effects = system.compiledEffects();
        int effectCount = system.effectCount();
        swapReplacedPools(effects);
        if (perEffect.length < effectCount) {
            perEffect = new int[Math.max(effectCount, perEffect.length * 2)];
        }
        Arrays.fill(perEffect, 0, effectCount, 0);
        int maxOwner = queue.maxOwnerSlot();
        for (int r = 0; r < queue.requests; r++) {
            perEffect[queue.effect[r]]++;
            maxOwner = Math.max(maxOwner, queue.owner[r] >>> 8);
        }
        for (int id = 0; id < effectCount; id++) {
            if (perEffect[id] > 0 && pool(id) == null && effects[id].gpu) {
                createPool(effects[id]);
            }
        }
        growOwners(maxOwner + 1);
        if (orderDirty) {
            reorder();
        }
        if (clear) {
            clear(ownerLive);
            for (int k = 0; k < poolCount; k++) {
                pools[k].reset();
            }
        }

        frame.projection.mul(frame.view, viewProjection);
        for (int p = 0; p < 6; p++) {
            viewProjection.frustumPlane(p, plane);
            planes[p * 4] = plane.x;
            planes[p * 4 + 1] = plane.y;
            planes[p * 4 + 2] = plane.z;
            planes[p * 4 + 3] = plane.w;
        }

        merged = poolCount > 0 && (anySortedPool() || (cpuSorted && cpuCount > 0));
        int cpuMerged = merged ? cpuCount : 0;
        if (merged) {
            beginMerged(frame, cpuBuffer, cpuOffset, cpuMerged);
        }
        for (int k = 0; k < poolCount; k++) {
            Pool pool = order[k];
            pool.frame(frame, dt, shiftX, shiftY, shiftZ, perEffect[pool.effect.id]);
        }
        if (merged) {
            finishMerged();
        }
        queueSharedReadback(cpuMerged);
        queue.requests = 0;
        drawBarrierPending = true;
    }

    /** True when this frame's particles (CPU batch included) are drawn by {@link #drawMerged}. */
    boolean merged() {
        return merged;
    }

    /** Draws every pool's own records on one side of the split plane (unmerged frames). */
    int drawPools(ParticleRenderer renderer, boolean behind) {
        if (poolCount == 0) {
            return 0;
        }
        barrierForDraw();
        int n = 0;
        for (int k = 0; k < poolCount; k++) {
            Pool p = pools[k];
            int estimate = behind ? p.lastBehind : p.lastFront;
            renderer.drawInstances(p.verts, 0L, estimate, p.args,
                    4L * (behind ? ParticleGpuCodegen.A_DRAW_BEHIND : ParticleGpuCodegen.A_DRAW_FRONT));
            n += estimate;
        }
        return n;
    }

    /** Draws the sorted records of a merged frame on one side of the split plane. */
    int drawMerged(ParticleRenderer renderer, boolean behind) {
        barrierForDraw();
        int estimate = behind ? lastMergedBehind : lastMerged - lastMergedBehind;
        renderer.drawInstances(drawVerts, 0L, estimate, margs,
                4L * (behind ? ParticleGpuCodegen.MA_DRAW_BEHIND : ParticleGpuCodegen.MA_DRAW_FRONT));
        return estimate;
    }

    private void barrierForDraw() {
        if (drawBarrierPending) {
            glMemoryBarrier(GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);
            drawBarrierPending = false;
        }
    }

    private boolean anySortedPool() {
        for (int k = 0; k < poolCount; k++) {
            if (pools[k].sorted) {
                return true;
            }
        }
        return false;
    }

    // ------------------------------------------------------------------------------------------------
    // Merged sort
    // ------------------------------------------------------------------------------------------------

    private void beginMerged(ParticleFrame f, int cpuBuffer, long cpuOffset, int cpuCount) {
        long needed = cpuCount;
        for (int k = 0; k < poolCount; k++) {
            needed += pools[k].cap;
        }
        growMerged(needed);
        mergedBegin.begin();
        mergedBegin.bindBuffer("mctl", mctl);
        mergedBegin.uniform1u("cpu_count", cpuCount);
        mergedBegin.dispatchGroups(1);
        mergedBegin.end();
        if (cpuCount > 0) {
            int prevRead = glGetInteger(GL_COPY_READ_BUFFER_BINDING), prevWrite = glGetInteger(GL_COPY_WRITE_BUFFER_BINDING);
            glBindBuffer(GL_COPY_READ_BUFFER, cpuBuffer);
            glBindBuffer(GL_COPY_WRITE_BUFFER, blend);
            glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, cpuOffset, 0L,
                    (long) cpuCount * ParticleVertexFormat.STRIDE);
            glBindBuffer(GL_COPY_READ_BUFFER, prevRead);
            glBindBuffer(GL_COPY_WRITE_BUFFER, prevWrite);
        }
        glMemoryBarrier(BARRIER | GL_BUFFER_UPDATE_BARRIER_BIT);
        if (cpuCount > 0) {
            cpuKeys.begin();
            cpuKeys.bindBuffer("blend", blend);
            cpuKeys.bindBuffer("mkeys", mkeys);
            cpuKeys.bindBuffer("mvals", mvals);
            cpuKeys.bindBuffer("mctl", mctl);
            cpuKeys.uniform1u("cpu_count", cpuCount);
            cpuKeys.uniform3f("cam", f.cameraPosition.x, f.cameraPosition.y, f.cameraPosition.z);
            cpuKeys.uniform3f("forward", -f.view.m02(), -f.view.m12(), -f.view.m22());
            splitUniforms(cpuKeys, f);
            cpuKeys.dispatch(cpuCount);
            cpuKeys.end();
            glMemoryBarrier(BARRIER);
        }
        // Sort size: this frame's CPU records plus room for the GPU records last read back (doubled: they grow).
        long want = cpuCount + 2L * Math.max(0, lastMerged - lastCpuMerged) + ParticleGpuCodegen.SORT_BLOCK;
        int size = ParticleGpuCodegen.SORT_BLOCK;
        while (size < want && size < mergedCap) {
            size <<= 1;
        }
        sortSize = size;
    }

    private void finishMerged() {
        int size = sortSize;
        sortPad.begin();
        sortPad.bindBuffer("mctl", mctl);
        sortPad.bindBuffer("mkeys", mkeys);
        sortPad.bindBuffer("mvals", mvals);
        sortPad.uniform1u("sort_size", size);
        sortPad.dispatch(size);
        sortPad.end();
        glMemoryBarrier(BARRIER);
        int blocks = size / ParticleGpuCodegen.SORT_BLOCK;
        local(0, blocks);
        for (int k = ParticleGpuCodegen.SORT_BLOCK * 2; k <= size; k <<= 1) {
            sortGlobal.begin();
            sortGlobal.bindBuffer("mkeys", mkeys);
            sortGlobal.bindBuffer("mvals", mvals);
            sortGlobal.uniform1u("stage_k", k);
            sortGlobal.uniform1u("sort_size", size);
            for (int j = k >> 1; j >= ParticleGpuCodegen.SORT_BLOCK; j >>= 1) {
                sortGlobal.uniform1u("stage_j", j);
                sortGlobal.dispatch(size / 2);
                glMemoryBarrier(BARRIER);
            }
            sortGlobal.end();
            local(k, blocks);
        }
        gather.begin();
        gather.bindBuffer("blend", blend);
        gather.bindBuffer("mvals", mvals);
        gather.bindBuffer("mctl", mctl);
        gather.bindBuffer("draw_verts", drawVerts);
        gather.uniform1u("sort_size", size);
        gather.dispatch(size);
        gather.end();
        glMemoryBarrier(BARRIER);
        mergedDraw.begin();
        mergedDraw.bindBuffer("mctl", mctl);
        mergedDraw.bindBuffer("margs", margs);
        mergedDraw.uniform1u("sort_size", size);
        mergedDraw.dispatchGroups(1);
        mergedDraw.end();
        glMemoryBarrier(BARRIER | GL_BUFFER_UPDATE_BARRIER_BIT);
    }

    private void local(int stageK, int blocks) {
        sortLocal.begin();
        sortLocal.bindBuffer("mkeys", mkeys);
        sortLocal.bindBuffer("mvals", mvals);
        sortLocal.uniform1u("stage_k", stageK);
        sortLocal.dispatchGroups(blocks);
        sortLocal.end();
        glMemoryBarrier(BARRIER);
    }

    private void growMerged(long needed) {
        int cap = mergedCap == 0 ? ParticleGpuCodegen.SORT_BLOCK : mergedCap;
        while (cap < needed) {
            cap <<= 1;
        }
        if (cap == mergedCap) {
            return;
        }
        if (mergedCap != 0) {
            glDeleteBuffers(new int[]{blend, mkeys, mvals, drawVerts});
            track(-(long) mergedCap * (ParticleVertexFormat.STRIDE * 2L + 8));
        }
        mergedCap = cap;
        blend = buffer((long) cap * ParticleVertexFormat.STRIDE);
        drawVerts = buffer((long) cap * ParticleVertexFormat.STRIDE);
        mkeys = buffer(cap * 4L);
        mvals = buffer(cap * 4L);
    }

    private static void splitUniforms(ComputeKernel d, ParticleFrame f) {
        if (f.split) {
            boolean above = f.splitA * f.cameraPosition.x + f.splitB * f.cameraPosition.y
                    + f.splitC * f.cameraPosition.z + f.splitD >= 0f;
            d.uniform4f("split", f.splitA, f.splitB, f.splitC, f.splitD);
            d.uniform1u("split_mode", above ? 1 : 2);
        } else {
            d.uniform4f("split", 0f, 0f, 0f, 0f);
            d.uniform1u("split_mode", 0);
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Shared readback: merged counters and per-owner live counts
    // ------------------------------------------------------------------------------------------------

    private void growOwners(int slots) {
        if (slots <= ownerCap) {
            return;
        }
        int cap = ownerCap;
        while (cap < slots) {
            cap <<= 1;
        }
        int grown = buffer(cap * 4L);
        clear(grown);
        int prevRead = glGetInteger(GL_COPY_READ_BUFFER_BINDING), prevWrite = glGetInteger(GL_COPY_WRITE_BUFFER_BINDING);
        glBindBuffer(GL_COPY_READ_BUFFER, ownerLive);
        glBindBuffer(GL_COPY_WRITE_BUFFER, grown);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0L, 0L, ownerCap * 4L);
        glBindBuffer(GL_COPY_READ_BUFFER, prevRead);
        glBindBuffer(GL_COPY_WRITE_BUFFER, prevWrite);
        glDeleteBuffers(ownerLive);
        track(-ownerCap * 4L);
        ownerLive = grown;
        ownerCap = cap;
        growStaging();
    }

    /** (Re)creates the shared staging ring for the current owner capacity; in-flight readbacks are dropped. */
    private void growStaging() {
        long bytes = ParticleGpuCodegen.M_SIZE * 4L + ownerCap * 4L;
        for (int s = 0; s < READBACK_SLOTS; s++) {
            if (fence[s] != 0L) {
                glDeleteSync(fence[s]);
                fence[s] = 0L;
            }
            if (staging[s] != 0) {
                glDeleteBuffers(staging[s]);
                track(-stagingBytes);
            }
            staging[s] = buffer(bytes);
        }
        stagingBytes = bytes;
        if (readBuf != null) {
            MemoryUtil.memFree(readBuf);
        }
        readBuf = MemoryUtil.memAlloc((int) bytes);
    }

    private void queueSharedReadback(int cpuMerged) {
        int s = slot;
        if (fence[s] != 0L) {
            return; // the GPU is more than READBACK_SLOTS frames behind: skip this frame's copy
        }
        int prevRead = glGetInteger(GL_COPY_READ_BUFFER_BINDING), prevWrite = glGetInteger(GL_COPY_WRITE_BUFFER_BINDING);
        glBindBuffer(GL_COPY_WRITE_BUFFER, staging[s]);
        glBindBuffer(GL_COPY_READ_BUFFER, mctl);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0L, 0L, ParticleGpuCodegen.M_SIZE * 4L);
        glBindBuffer(GL_COPY_READ_BUFFER, ownerLive);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0L, ParticleGpuCodegen.M_SIZE * 4L,
                ownerCap * 4L);
        glBindBuffer(GL_COPY_READ_BUFFER, prevRead);
        glBindBuffer(GL_COPY_WRITE_BUFFER, prevWrite);
        fence[s] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        fenceFrame[s] = merged ? frameId : -frameId;
        fenceCpu[s] = cpuMerged;
        slot = (s + 1) % READBACK_SLOTS;
    }

    private void readbackShared() {
        for (int n = 0; n < READBACK_SLOTS; n++) {
            int s = (slot + n) % READBACK_SLOTS;
            long fs = fence[s];
            if (fs == 0L) {
                continue;
            }
            int status = glClientWaitSync(fs, GL_SYNC_FLUSH_COMMANDS_BIT, 0L);
            if (status != GL_ALREADY_SIGNALED && status != GL_CONDITION_SATISFIED) {
                continue;
            }
            glDeleteSync(fs);
            fence[s] = 0L;
            int prev = glGetInteger(GL_COPY_READ_BUFFER_BINDING);
            glBindBuffer(GL_COPY_READ_BUFFER, staging[s]);
            readBuf.clear();
            glGetBufferSubData(GL_COPY_READ_BUFFER, 0L, readBuf);
            glBindBuffer(GL_COPY_READ_BUFFER, prev);
            long frame = Math.abs(fenceFrame[s]);
            if (fenceFrame[s] > 0) {
                lastMerged = readBuf.getInt(ParticleGpuCodegen.M_COUNT * 4);
                lastMergedBehind = Math.min(lastMerged, readBuf.getInt(ParticleGpuCodegen.M_BEHIND * 4));
                lastCpuMerged = fenceCpu[s];
            }
            queue.observeOwnerCounts(readBuf, ParticleGpuCodegen.M_SIZE * 4, ownerCap, frame);
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Stats
    // ------------------------------------------------------------------------------------------------

    /** Live GPU particles as last read back (a few frames old). */
    public int lastAlive() {
        int n = 0;
        for (int k = 0; k < poolCount; k++) {
            n += pools[k].lastAlive;
        }
        return n;
    }

    /** GPU particles that passed culling, as last read back (merged frames count the CPU batch too). */
    public int lastVisible() {
        if (merged) {
            return lastMerged;
        }
        int n = 0;
        for (int k = 0; k < poolCount; k++) {
            n += pools[k].lastBehind + pools[k].lastFront;
        }
        return n;
    }

    /** Spawns the pools refused (no free slot, a full inbox), as last read back. */
    public long spawnsDroppedTotal() {
        long n = 0;
        for (int k = 0; k < poolCount; k++) {
            n += pools[k].lastDropped;
        }
        return n;
    }

    public int poolCount() {
        return poolCount;
    }

    /** Bytes of GPU memory held (pools, the merged sort, staging, collision data), tracked as {@code PARTICLES}. */
    public long gpuBytes() {
        return trackedBytes;
    }

    /** The GLSL of one kernel of {@code effect}'s pool (debug views); null when it has no pool. */
    public String poolSource(ParticleEffect effect, String kernel) {
        Pool p = poolOf(effect);
        return p == null ? null : ParticleGpuCodegen.source(p.effect, kernel);
    }

    /** Event records {@code effect}'s pool may write per frame now (grows after an overflow); 0 without a pool. */
    int eventCapacity(ParticleEffect effect) {
        Pool p = poolOf(effect);
        return p == null ? 0 : p.eventCap;
    }

    private Pool poolOf(ParticleEffect effect) {
        for (int k = 0; k < poolCount; k++) {
            if (pools[k].effect.source == effect) {
                return pools[k];
            }
        }
        return null;
    }

    // ------------------------------------------------------------------------------------------------
    // Pools
    // ------------------------------------------------------------------------------------------------

    private Pool pool(int effectId) {
        return effectId < byEffect.length ? byEffect[effectId] : null;
    }

    private void createPool(CompiledEffect e) {
        addPool(new Pool(e, null));
    }

    private void addPool(Pool p) {
        CompiledEffect e = p.effect;
        if (e.id >= byEffect.length) {
            byEffect = Arrays.copyOf(byEffect, Math.max(e.id + 1, byEffect.length * 2));
        }
        byEffect[e.id] = p;
        if (poolCount == pools.length) {
            pools = Arrays.copyOf(pools, pools.length * 2);
            order = Arrays.copyOf(order, pools.length);
        }
        pools[poolCount++] = p;
        orderDirty = true;
        for (CompiledEffect t : e.subTarget) {
            if (t != null && t.gpu && pool(t.id) == null) {
                createPool(t);
            }
        }
    }

    /**
     * A hot-swapped effect ({@link ParticleSystem#replace}: same id, new compiled effect) gets a new pool — the
     * program bakes the parameters — that adopts the old pool's particles when the layout allows (same capacity and
     * attributes): they keep flying under the new parameters, as on the CPU. Otherwise they are dropped.
     */
    private void swapReplacedPools(CompiledEffect[] effects) {
        for (int k = poolCount - 1; k >= 0; k--) {
            Pool old = pools[k];
            CompiledEffect now = effects[old.effect.id];
            if (now == old.effect) {
                continue;
            }
            pools[k] = pools[--poolCount];
            pools[poolCount] = null;
            byEffect[old.effect.id] = null;
            orderDirty = true;
            boolean adopt = now.gpu && now.gpuCapacity == old.cap
                    && ParticleGpuCodegen.particleWords(now) == ParticleGpuCodegen.particleWords(old.effect);
            if (adopt) {
                addPool(new Pool(now, old));
            }
            old.close(adopt);
            if (!adopt && now.gpu) {
                createPool(now);
            }
        }
    }

    /** Stepping order: depth-first from the pools nothing targets, a parent before the pools its sub-emitters fill. */
    private void reorder() {
        boolean[] placed = new boolean[poolCount];
        int n = 0;
        for (int k = 0; k < poolCount; k++) {
            if (!targeted(pools[k])) {
                n = visit(k, placed, n);
            }
        }
        for (int k = 0; k < poolCount; k++) {
            n = visit(k, placed, n);
        }
        orderDirty = false;
    }

    private int visit(int index, boolean[] placed, int n) {
        if (placed[index]) {
            return n;
        }
        placed[index] = true;
        Pool p = pools[index];
        order[n++] = p;
        for (CompiledEffect t : p.effect.subTarget) {
            Pool child = t == null ? null : pool(t.id);
            if (child != null) {
                n = visit(indexOf(child), placed, n);
            }
        }
        return n;
    }

    private int indexOf(Pool p) {
        for (int k = 0; k < poolCount; k++) {
            if (pools[k] == p) {
                return k;
            }
        }
        throw new IllegalStateException("pool not registered");
    }

    private boolean targeted(Pool p) {
        for (int k = 0; k < poolCount; k++) {
            if (pools[k] == p) {
                continue;
            }
            for (CompiledEffect t : pools[k].effect.subTarget) {
                if (t == p.effect) {
                    return true;
                }
            }
        }
        return false;
    }

    // ------------------------------------------------------------------------------------------------
    // GL helpers
    // ------------------------------------------------------------------------------------------------

    private void track(long delta) {
        if (delta > 0) {
            GpuMemoryTracker.getInstance().track(GpuMemoryTracker.Category.PARTICLES, delta);
        } else if (delta < 0) {
            GpuMemoryTracker.getInstance().untrack(GpuMemoryTracker.Category.PARTICLES, -delta);
        }
        trackedBytes += delta;
    }

    private int buffer(long bytes) {
        int id = glGenBuffers();
        int prev = glGetInteger(GL_COPY_WRITE_BUFFER_BINDING);
        glBindBuffer(GL_COPY_WRITE_BUFFER, id);
        glBufferData(GL_COPY_WRITE_BUFFER, Math.max(16, bytes), GL_DYNAMIC_COPY);
        glBindBuffer(GL_COPY_WRITE_BUFFER, prev);
        track(Math.max(16, bytes));
        return id;
    }

    private int replace(int old, long oldBytes, long bytes) {
        glDeleteBuffers(old);
        track(-Math.max(16, oldBytes));
        return buffer(bytes);
    }

    private static void upload(int buffer, ByteBuffer data) {
        int prev = glGetInteger(GL_COPY_WRITE_BUFFER_BINDING);
        glBindBuffer(GL_COPY_WRITE_BUFFER, buffer);
        glBufferSubData(GL_COPY_WRITE_BUFFER, 0L, data);
        glBindBuffer(GL_COPY_WRITE_BUFFER, prev);
    }

    private static void clear(int buffer) {
        int prev = glGetInteger(GL_COPY_WRITE_BUFFER_BINDING);
        glBindBuffer(GL_COPY_WRITE_BUFFER, buffer);
        glClearBufferData(GL_COPY_WRITE_BUFFER, GL_R32I, GL_RED_INTEGER, GL_INT, (ByteBuffer) null);
        glBindBuffer(GL_COPY_WRITE_BUFFER, prev);
    }

    private static ComputeKernel merged(String kernel) {
        return new ComputeKernel("fx " + kernel, ParticleGpuCodegen.mergedSource(kernel));
    }

    /** One GPU effect's simulation state. */
    private final class Pool {
        final CompiledEffect effect;
        final boolean sorted;
        final int cap;
        final ComputeKernel reset, prepSim, simulate, spawn, prepSub, subspawn, prepPack, pack, prepDraw;
        // particle buffers (a hot-swap successor adopts them)
        final int parts, dead, ctl, inbox, inboxCtl;
        final int[] alive = new int[2];
        final long particleBytes;
        // the pool's own buffers
        final int args, verts;
        int events;
        int eventCap = ParticleGpuCodegen.EVENT_CAPACITY;
        long bytes;
        int cur;
        // spawn requests
        int reqs;
        int reqCapacity;
        ByteBuffer reqStage;
        // readback ring
        final int[] staging = new int[READBACK_SLOTS];
        final long[] fence = new long[READBACK_SLOTS];
        final double[] fenceAnchorX = new double[READBACK_SLOTS], fenceAnchorY = new double[READBACK_SLOTS],
                fenceAnchorZ = new double[READBACK_SLOTS];
        int slot;
        ByteBuffer readBuf;
        final float[] frames;
        // last read back
        int lastAlive, lastBehind, lastFront, lastDropped;
        int growEventsTo;

        private ComputeKernel kernel(String kernel) {
            return new ComputeKernel("fx " + effect.source.name() + "/" + kernel, ParticleGpuCodegen.source(effect, kernel));
        }

        Pool(CompiledEffect e, Pool adopt) {
            this.effect = e;
            this.sorted = ParticleGpuCodegen.sorted(e);
            this.cap = e.gpuCapacity;
            reset = kernel("reset");
            prepSim = kernel("prep_sim");
            simulate = kernel("simulate");
            spawn = kernel("spawn");
            prepSub = kernel("prep_sub");
            subspawn = kernel("subspawn");
            prepPack = kernel("prep_pack");
            pack = kernel("pack");
            prepDraw = kernel("prep_draw");
            if (adopt != null) {
                parts = adopt.parts;
                dead = adopt.dead;
                alive[0] = adopt.alive[0];
                alive[1] = adopt.alive[1];
                ctl = adopt.ctl;
                inbox = adopt.inbox;
                inboxCtl = adopt.inboxCtl;
                cur = adopt.cur;
                particleBytes = adopt.particleBytes;
            } else {
                long before = trackedBytes;
                parts = buffer((long) cap * ParticleGpuCodegen.particleWords(e) * 4);
                dead = buffer((long) cap * 4);
                alive[0] = buffer((long) cap * 4);
                alive[1] = buffer((long) cap * 4);
                ctl = buffer(ParticleGpuCodegen.C_SIZE * 4L);
                inbox = buffer((long) cap * ParticleGpuCodegen.SUBSPAWN_WORDS * 4);
                inboxCtl = buffer(16);
                particleBytes = trackedBytes - before;
            }
            long before = trackedBytes;
            args = buffer(ParticleGpuCodegen.A_SIZE * 4L);
            verts = buffer((long) cap * ParticleVertexFormat.STRIDE);
            events = buffer(eventBytes(eventCap));
            for (int s = 0; s < READBACK_SLOTS; s++) {
                staging[s] = buffer(stagingBytes(eventCap));
            }
            bytes = trackedBytes - before;
            readBuf = MemoryUtil.memAlloc((int) stagingBytes(eventCap));
            frames = new float[ParticleGpuCodegen.frameVec4s(e) * 4];
            growRequests(64);
            if (adopt == null) {
                reset();
            }
        }

        long eventBytes(int capacity) {
            return (long) capacity * ParticleGpuCodegen.EVENT_WORDS * 4;
        }

        long stagingBytes(int capacity) {
            return ParticleGpuCodegen.C_SIZE * 4L + eventBytes(capacity);
        }

        void growRequests(int records) {
            if (records <= reqCapacity) {
                return;
            }
            int capacity = Math.max(records, reqCapacity * 2);
            if (reqs != 0) {
                glDeleteBuffers(reqs);
                long old = (long) reqCapacity * ParticleGpuCodegen.SPAWN_WORDS * 4;
                track(-old);
                bytes -= old;
            }
            if (reqStage != null) {
                MemoryUtil.memFree(reqStage);
            }
            reqCapacity = capacity;
            reqs = buffer((long) capacity * ParticleGpuCodegen.SPAWN_WORDS * 4);
            bytes += (long) capacity * ParticleGpuCodegen.SPAWN_WORDS * 4;
            reqStage = MemoryUtil.memAlloc(capacity * ParticleGpuCodegen.SPAWN_WORDS * 4);
        }

        /** Grows the event ring (and its staging) after a frame overflowed it; in-flight readbacks are dropped. */
        void growEvents(int capacity) {
            for (int s = 0; s < READBACK_SLOTS; s++) {
                if (fence[s] != 0L) {
                    glDeleteSync(fence[s]);
                    fence[s] = 0L;
                }
                glDeleteBuffers(staging[s]);
                track(-stagingBytes(eventCap));
                bytes -= stagingBytes(eventCap);
                staging[s] = buffer(stagingBytes(capacity));
                bytes += stagingBytes(capacity);
            }
            glDeleteBuffers(events);
            track(-eventBytes(eventCap));
            bytes -= eventBytes(eventCap);
            events = buffer(eventBytes(capacity));
            bytes += eventBytes(capacity);
            MemoryUtil.memFree(readBuf);
            readBuf = MemoryUtil.memAlloc((int) stagingBytes(capacity));
            eventCap = capacity;
        }

        void reset() {
            reset.begin();
            reset.bindBuffer("dead", dead);
            reset.bindBuffer("ctl", ctl);
            reset.bindBuffer("inbox_ctl", inboxCtl);
            reset.dispatch(cap);
            reset.end();
            glMemoryBarrier(BARRIER);
            cur = 0;
        }

        /** Binds the inboxes of this pool's sub-emitter targets to {@code d}'s sub takes (those it declares). */
        private void bindSubs(ComputeKernel d) {
            CompiledEffect[] targets = effect.subTarget;
            for (int k = 0; k < targets.length; k++) {
                String name = "sub" + k;
                if (!d.hasBuffer(name)) {
                    continue;
                }
                Pool t = targets[k] == null || targets[k] == effect ? this : pool(targets[k].id);
                d.bindBuffer(name, t != null ? t.inbox : dummy);
                d.bindBuffer(name + "_ctl", t != null ? t.inboxCtl : dummy);
                d.uniform1u(name + "_cap", t != null ? t.cap : 0);
            }
        }

        void frame(ParticleFrame f, float dt, float sx, float sy, float sz, int requests) {
            if (growEventsTo > eventCap) {
                growEvents(growEventsTo);
            }
            int in = alive[cur], out = alive[1 - cur];
            boolean wantEvents = system.hasOwnerListener();

            prepSim.begin();
            prepSim.bindBuffer("ctl", ctl);
            prepSim.bindBuffer("args", args);
            prepSim.dispatchGroups(1);
            prepSim.end();
            glMemoryBarrier(BARRIER);

            simulate.begin();
            simulate.bindBuffer("parts", parts);
            simulate.bindBuffer("alive_in", in);
            simulate.bindBuffer("alive_out", out);
            simulate.bindBuffer("dead", dead);
            simulate.bindBuffer("ctl", ctl);
            simulate.bindBuffer("events", events);
            simulate.bindBuffer("owner_live", ownerLive);
            simulate.bindBuffer("heights", heightBuffer);
            simulate.bindBuffer("volume", volumeBuffer);
            bindSubs(simulate);
            simulate.uniform1f("dt", dt);
            simulate.uniform3f("wind", queue.windX, queue.windY, queue.windZ);
            simulate.uniform3f("shift", sx, sy, sz);
            simulate.uniform1u("want_events", wantEvents ? 1 : 0);
            simulate.uniform1u("event_cap", eventCap);
            simulate.uniform4f("field", (float) (fieldX0 - anchorX), (float) (fieldZ0 - anchorZ), fieldCell,
                    fieldOn ? 1f : 0f);
            simulate.uniform4f("field_size", fieldW, fieldD, (float) anchorY, 0f);
            simulate.uniform4f("vol_origin", (float) (volX0 - anchorX), (float) (volY0 - anchorY),
                    (float) (volZ0 - anchorZ), volumeOn ? 1f : 0f);
            simulate.uniform4f("vol_size", volSx, volSy, volSz, 0f);
            simulate.dispatchIndirect(args, 4L * ParticleGpuCodegen.A_SIM);
            simulate.end();
            glMemoryBarrier(BARRIER);

            if (requests > 0) {
                int total = uploadRequests(requests);
                if (total > 0) {
                    spawn.begin();
                    spawn.bindBuffer("parts", parts);
                    spawn.bindBuffer("reqs", reqs);
                    spawn.bindBuffer("dead", dead);
                    spawn.bindBuffer("alive_out", out);
                    spawn.bindBuffer("ctl", ctl);
                    spawn.bindBuffer("owner_live", ownerLive);
                    bindSubs(spawn);
                    spawn.uniform1u("req_count", requests);
                    spawn.uniform1u("total", total);
                    spawn.uniform1f("dt", dt);
                    spawn.uniform3f("wind", queue.windX, queue.windY, queue.windZ);
                    spawn.dispatch(total);
                    spawn.end();
                    glMemoryBarrier(BARRIER);
                }
            }

            // Children the parents (stepped before this pool) appended to the inbox.
            prepSub.begin();
            prepSub.bindBuffer("inbox_ctl", inboxCtl);
            prepSub.bindBuffer("args", args);
            prepSub.uniform1u("inbox_cap", cap);
            prepSub.dispatchGroups(1);
            prepSub.end();
            glMemoryBarrier(BARRIER);
            subspawn.begin();
            subspawn.bindBuffer("parts", parts);
            subspawn.bindBuffer("inbox", inbox);
            subspawn.bindBuffer("inbox_ctl", inboxCtl);
            subspawn.bindBuffer("dead", dead);
            subspawn.bindBuffer("alive_out", out);
            subspawn.bindBuffer("ctl", ctl);
            subspawn.bindBuffer("owner_live", ownerLive);
            bindSubs(subspawn);
            subspawn.uniform1u("inbox_cap", cap);
            subspawn.uniform1f("dt", dt);
            subspawn.uniform3f("wind", queue.windX, queue.windY, queue.windZ);
            subspawn.dispatchIndirect(args, 4L * ParticleGpuCodegen.A_SUB);
            subspawn.end();
            glMemoryBarrier(BARRIER);

            prepPack.begin();
            prepPack.bindBuffer("ctl", ctl);
            prepPack.bindBuffer("args", args);
            prepPack.dispatchGroups(1);
            prepPack.end();
            glMemoryBarrier(BARRIER);

            int[] codes = effect.frames;
            for (int k = 0; k < frames.length; k++) {
                frames[k] = k < codes.length ? codes[k] : 0f;
            }
            pack.begin();
            pack.bindBuffer("parts", parts);
            pack.bindBuffer("alive_out", out);
            pack.bindBuffer("ctl", ctl);
            pack.bindBuffer("verts", verts);
            pack.bindBuffer("blend", merged ? blend : dummy);
            pack.bindBuffer("mkeys", merged ? mkeys : dummy);
            pack.bindBuffer("mvals", merged ? mvals : dummy);
            pack.bindBuffer("mctl", merged ? mctl : dummy);
            pack.uniform4fv("frames", frames);
            pack.uniform4fv("planes", planes);
            pack.uniform3f("offset", (float) (anchorX - f.originX), (float) (anchorY - f.originY),
                    (float) (anchorZ - f.originZ));
            pack.uniform3f("cam", f.cameraPosition.x, f.cameraPosition.y, f.cameraPosition.z);
            pack.uniform3f("forward", -f.view.m02(), -f.view.m12(), -f.view.m22());
            float maxDist = f.maxDistance;
            pack.uniform1f("max_dist2", maxDist == Float.POSITIVE_INFINITY ? Float.MAX_VALUE : maxDist * maxDist);
            splitUniforms(pack, f);
            pack.uniform1u("merged", merged ? 1 : 0);
            pack.dispatchIndirect(args, 4L * ParticleGpuCodegen.A_PACK);
            pack.end();
            glMemoryBarrier(BARRIER);

            prepDraw.begin();
            prepDraw.bindBuffer("ctl", ctl);
            prepDraw.bindBuffer("args", args);
            prepDraw.bindBuffer("inbox_ctl", inboxCtl);
            prepDraw.uniform1u("inbox_cap", cap);
            prepDraw.dispatchGroups(1);
            prepDraw.end();
            glMemoryBarrier(BARRIER | GL_BUFFER_UPDATE_BARRIER_BIT);

            queueReadback();
            cur = 1 - cur;
        }

        /** Groups this frame's requests for the effect into Spawn records; returns the particle total. */
        private int uploadRequests(int requests) {
            growRequests(requests);
            ByteBuffer b = reqStage;
            b.clear();
            int total = 0;
            ParticleGpuQueue q = queue;
            int id = effect.id;
            for (int r = 0; r < q.requests; r++) {
                if (q.effect[r] != id) {
                    continue;
                }
                b.putInt(total).putInt(q.count[r]).putInt(q.owner[r]).putInt(q.tint[r]).putInt(q.seed[r]);
                b.putFloat((float) (q.x[r] - anchorX)).putFloat((float) (q.y[r] - anchorY))
                        .putFloat((float) (q.z[r] - anchorZ));
                b.putFloat(q.dx[r]).putFloat(q.dy[r]).putFloat(q.dz[r]).putFloat(q.preAge[r]);
                b.putFloat(q.ivx[r]).putFloat(q.ivy[r]).putFloat(q.ivz[r]);
                b.putFloat(q.sizeScale[r]).putFloat(q.speedScale[r]).putFloat(0f).putFloat(0f).putFloat(0f);
                total += q.count[r];
                q.markUploaded(q.owner[r], frameId);
            }
            b.flip();
            upload(reqs, b);
            return total;
        }

        private void queueReadback() {
            int s = slot;
            if (fence[s] != 0L) {
                return;
            }
            int prevRead = glGetInteger(GL_COPY_READ_BUFFER_BINDING);
            int prevWrite = glGetInteger(GL_COPY_WRITE_BUFFER_BINDING);
            glBindBuffer(GL_COPY_WRITE_BUFFER, staging[s]);
            glBindBuffer(GL_COPY_READ_BUFFER, ctl);
            glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 0, ParticleGpuCodegen.C_SIZE * 4L);
            glBindBuffer(GL_COPY_READ_BUFFER, events);
            glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, ParticleGpuCodegen.C_SIZE * 4L,
                    eventBytes(eventCap));
            glBindBuffer(GL_COPY_READ_BUFFER, prevRead);
            glBindBuffer(GL_COPY_WRITE_BUFFER, prevWrite);
            fence[s] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            fenceAnchorX[s] = anchorX;
            fenceAnchorY[s] = anchorY;
            fenceAnchorZ[s] = anchorZ;
            slot = (s + 1) % READBACK_SLOTS;
        }

        /** Consumes every finished readback, oldest first, without waiting. */
        void readback(double ax, double ay, double az) {
            for (int n = 0; n < READBACK_SLOTS; n++) {
                int s = (slot + n) % READBACK_SLOTS;
                long fs = fence[s];
                if (fs == 0L) {
                    continue;
                }
                int status = glClientWaitSync(fs, GL_SYNC_FLUSH_COMMANDS_BIT, 0L);
                if (status != GL_ALREADY_SIGNALED && status != GL_CONDITION_SATISFIED) {
                    continue;
                }
                glDeleteSync(fs);
                fence[s] = 0L;
                int prev = glGetInteger(GL_COPY_READ_BUFFER_BINDING);
                glBindBuffer(GL_COPY_READ_BUFFER, staging[s]);
                readBuf.clear();
                glGetBufferSubData(GL_COPY_READ_BUFFER, 0, readBuf);
                glBindBuffer(GL_COPY_READ_BUFFER, prev);
                ByteBuffer b = readBuf;
                lastAlive = b.getInt(ParticleGpuCodegen.C_OUT * 4);
                lastBehind = b.getInt(ParticleGpuCodegen.C_BEHIND * 4);
                lastFront = b.getInt(ParticleGpuCodegen.C_FRONT * 4);
                lastDropped = b.getInt(ParticleGpuCodegen.C_DROPPED * 4);
                int count = b.getInt(ParticleGpuCodegen.C_EVENTS * 4);
                int shown = Math.min(count, eventCap);
                if (count > shown) {
                    queue.eventsDroppedTotal += count - shown;
                    int want = eventCap;
                    while (want < count && want < ParticleGpuCodegen.MAX_EVENT_CAPACITY) {
                        want <<= 1;
                    }
                    growEventsTo = Math.max(growEventsTo, want);
                }
                float dx = (float) (fenceAnchorX[s] - ax), dy = (float) (fenceAnchorY[s] - ay),
                        dz = (float) (fenceAnchorZ[s] - az);
                int base = ParticleGpuCodegen.C_SIZE * 4;
                for (int ev = 0; ev < shown; ev++) {
                    int o = base + ev * ParticleGpuCodegen.EVENT_WORDS * 4;
                    int owner = b.getInt(o);
                    if (owner == 0) {
                        continue;
                    }
                    queue.post(owner, b.getInt(o + 4), b.getFloat(o + 8) + dx, b.getFloat(o + 12) + dy,
                            b.getFloat(o + 16) + dz, b.getFloat(o + 20), b.getFloat(o + 24), b.getFloat(o + 28));
                }
            }
        }

        /** Releases the pool; {@code adopted}: its particle buffers live on in a successor pool. */
        void close(boolean adopted) {
            for (ComputeKernel d : new ComputeKernel[]{reset, prepSim, simulate, spawn, prepSub, subspawn,
                    prepPack, pack, prepDraw}) {
                d.close();
            }
            for (int s = 0; s < READBACK_SLOTS; s++) {
                if (fence[s] != 0L) {
                    glDeleteSync(fence[s]);
                    fence[s] = 0L;
                }
            }
            glDeleteBuffers(new int[]{args, verts, events, reqs, staging[0], staging[1], staging[2]});
            track(-bytes);
            bytes = 0;
            if (!adopted) {
                glDeleteBuffers(new int[]{parts, dead, alive[0], alive[1], ctl, inbox, inboxCtl});
                track(-particleBytes);
            }
            MemoryUtil.memFree(readBuf);
            MemoryUtil.memFree(reqStage);
        }
    }

    @Override
    public void close() {
        if (closed) {
            return;
        }
        closed = true;
        for (int k = 0; k < poolCount; k++) {
            pools[k].close(false);
            pools[k] = null;
        }
        poolCount = 0;
        for (ComputeKernel d : new ComputeKernel[]{mergedBegin, cpuKeys, sortPad, sortLocal, sortGlobal, gather,
                mergedDraw}) {
            d.close();
        }
        for (int s = 0; s < READBACK_SLOTS; s++) {
            if (fence[s] != 0L) {
                glDeleteSync(fence[s]);
            }
        }
        glDeleteBuffers(new int[]{dummy, heightBuffer, volumeBuffer, ownerLive, blend, mkeys, mvals, drawVerts, mctl,
                margs, staging[0], staging[1], staging[2]});
        MemoryUtil.memFree(readBuf);
        track(-trackedBytes);
    }
}
