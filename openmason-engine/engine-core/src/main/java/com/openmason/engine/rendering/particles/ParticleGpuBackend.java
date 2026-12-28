package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.compute.ComputeKernel;
import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

import static com.openmason.engine.rendering.particles.wire.ParticleApi.I32;
import static com.openmason.engine.rendering.particles.wire.ParticleApi.I64;

/**
 * The GPU's side of a {@link ParticleRenderer}: it simulates the system's {@link ParticleEffect.Simulation#GPU GPU
 * effects} in compute kernels and draws them with the CPU's particles, sorted together where that shows (OM #100; the
 * engine's {@code gpu_backend.hpp} says how). {@link ParticleRenderer#gpu()} has it once a system running GPU effects was
 * prepared; requires OpenGL 4.3 ({@link #isSupported()}).
 *
 * <h2>Collision</h2>
 * {@link #setCollisionVolume} (voxel solid heights around the action, e.g. sampled from the host's
 * {@link ParticleCollider}) gives GPU particles the CPU collider's behaviour — walls, floors, partial blocks; without
 * one, {@link #setHeightField} is solid ground below its heights.
 *
 * <p>Random numbers differ from the CPU backend, so the two match statistically. Render thread only.
 */
public final class ParticleGpuBackend {

    // mfx_renderer_info
    private static final int GPU_BYTES = 24, ALIVE = 48, VISIBLE = 52, POOLS = 56, SPAWNS_DROPPED = 64;

    private final ParticleRenderer renderer;
    private final ParticleSystem system;

    ParticleGpuBackend(ParticleRenderer renderer, ParticleSystem system) {
        this.renderer = renderer;
        this.system = system;
    }

    /** True where OpenGL 4.3 compute is available on the current context. */
    public static boolean isSupported() {
        return ComputeKernel.isSupported();
    }

    public ParticleSystem system() {
        return system;
    }

    /**
     * Solid heights (0..1 of each unit cell, its bottom slab blocking, as {@link ParticleCollider#solidHeight}) for a
     * {@code sx × sy × sz} block of cells whose minimum corner is world cell {@code (x0, y0, z0)}: GPU particles then
     * collide exactly like CPU ones (walls, floors, snow layers, stair treads). {@code heights} holds one byte per
     * cell ({@code round(h × 255)}), x fastest, then z, then y. Copied now; call again when the area or terrain
     * changes. Cells outside the volume are air.
     */
    public void setCollisionVolume(int x0, int y0, int z0, int sx, int sy, int sz, byte[] heights) {
        long cells = (long) sx * sy * sz;
        if (heights.length < cells) {
            throw new IllegalArgumentException("collision volume " + sx + "x" + sy + "x" + sz + " needs " + cells + " heights");
        }
        try (Arena arena = Arena.ofConfined()) {
            volume(x0, y0, z0, sx, sy, sz, arena.allocateFrom(ValueLayout.JAVA_BYTE, heights));
        }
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
        volume(0, 0, 0, 0, 0, 0, MemorySegment.NULL);
    }

    private void volume(int x0, int y0, int z0, int sx, int sy, int sz, MemorySegment heights) {
        try {
            ParticleApi.check((int) ParticleApi.RENDERER_VOLUME.invokeExact(renderer.open(), x0, y0, z0, sx, sy, sz, heights));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /**
     * Ground for colliding GPU effects without a {@link #setCollisionVolume volume}: a {@code width × depth} grid of
     * surface heights (world Y, row-major in z), cell (0, 0) at world {@code (x0, z0)}, cells {@code cell} blocks
     * wide; solid below the heights. Particles outside the grid never collide. Copied now.
     */
    public void setHeightField(double x0, double z0, float cell, int width, int depth, float[] heights) {
        if (heights.length < (long) width * depth) {
            throw new IllegalArgumentException("height field " + width + "x" + depth + " needs " + (long) width * depth
                    + " heights");
        }
        try (Arena arena = Arena.ofConfined()) {
            ground(x0, z0, cell, width, depth, arena.allocateFrom(ValueLayout.JAVA_FLOAT, heights));
        }
    }

    /** GPU particles stop colliding with the height field. */
    public void clearHeightField() {
        ground(0, 0, 1f, 0, 0, MemorySegment.NULL);
    }

    private void ground(double x0, double z0, float cell, int width, int depth, MemorySegment heights) {
        try {
            ParticleApi.check((int) ParticleApi.RENDERER_GROUND.invokeExact(renderer.open(), x0, z0, cell, width, depth,
                    heights));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Live GPU particles as last read back (a few frames old). */
    public int lastAlive() { return renderer.info().get(I32, ALIVE); }
    /** GPU particles that passed culling, as last read back (sorted together, the CPU batch is counted too). */
    public int lastVisible() { return renderer.info().get(I32, VISIBLE); }
    /** Spawns the pools refused (no free slot, a full inbox), as last read back. */
    public long spawnsDroppedTotal() { return renderer.info().get(I64, SPAWNS_DROPPED); }
    /** Effects with a pool of their own. */
    public int poolCount() { return renderer.info().get(I32, POOLS); }
    /** Bytes of GPU memory held (pools, the merged sort, readbacks, collision data), tracked as {@code PARTICLES}. */
    public long gpuBytes() { return renderer.info().get(I64, GPU_BYTES); }

    /** The GLSL of one kernel of {@code effect}'s pool (debug views). */
    public String poolSource(ParticleEffect effect, String kernel) {
        return system.kernel(effect, kernel);
    }

    /** Event records {@code effect}'s pool may write per frame now (grows after an overflow); 0 without a pool. */
    int eventCapacity(ParticleEffect effect) {
        try {
            return (int) ParticleApi.RENDERER_EVENTS.invokeExact(renderer.open(), system.id(effect));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }
}
