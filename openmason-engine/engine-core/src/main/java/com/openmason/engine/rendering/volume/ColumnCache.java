package com.openmason.engine.rendering.volume;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.shaders.ShaderProgram;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;
import java.util.List;

import static com.openmason.engine.rendering.volume.VolumeInputs.ADDR;
import static com.openmason.engine.rendering.volume.VolumeInputs.F32;
import static com.openmason.engine.rendering.volume.VolumeInputs.I32;
import static com.openmason.engine.rendering.volume.VolumeInputs.I64;
import static com.openmason.engine.rendering.volume.VolumeInputs.check;
import static com.openmason.engine.rendering.volume.VolumeInputs.live;

/**
 * A medium's columns resolved once a frame on camera-centred grids, instead of once a sample ({@code mvi_columns_*},
 * #185). The column is the host's GLSL ({@code volColumn}, contract in {@code /shaders/volume/volume_columns.frag}); the
 * grids, targets and mips and what is due when are the engine's. Each frame: {@link #place}, set the modules'
 * uniforms on {@link #program}s, {@link #draw}, hand {@link #texture}s to the receivers.
 *
 * <p>Grids lie side by side in every texture. GL thread only; {@link #draw} leaves the GL state as it was.
 */
public final class ColumnCache implements AutoCloseable {

    /**
     * @param texel blocks a texel
     * @param snap  the grid moves in steps of this many texels, so what is built from its mips does not crawl
     * @param every frames between draws while it stays put; it is drawn whenever it moves
     */
    public record Grid(float texel, int snap, int every) {
    }

    /**
     * @param format   what it holds; not {@link StreamedMap.Format#RGB16F}
     * @param maxLevel mip levels built after its pass, 0 for none
     * @param unit     the texture unit later passes find it on, -1 when they do not read it
     */
    public record Target(StreamedMap.Format format, int maxLevel, int unit) {
    }

    /** A pass: the GLSL that defines its {@code volColumn}, includes resolved, and what its outputs go into. */
    public record Pass(String module, List<Target> targets) {
        public Pass {
            targets = List.copyOf(targets);
        }
    }

    /** The engine's stage a module is spliced into. */
    public static final String STAGE = "/shaders/volume/volume_columns.frag";

    private static final MethodHandle CREATE = VolumeInputs.maker("mvi_columns_create", ADDR);
    private static final MethodHandle DESTROY = VolumeInputs.destroyer("mvi_columns_destroy");
    private static final MethodHandle PROGRAMS = VolumeInputs.status("mvi_columns_programs", ADDR, ADDR, I32);
    private static final MethodHandle TEXTURES = VolumeInputs.status("mvi_columns_textures", ADDR, ADDR, I32);
    private static final MethodHandle GPU_BYTES = VolumeInputs.bytes("mvi_columns_gpu_bytes");
    private static final MethodHandle PLACE = VolumeInputs.status("mvi_columns_place", ADDR, ADDR, F32, F32, ADDR);
    private static final MethodHandle DRAW = VolumeInputs.status("mvi_columns_draw", ADDR);

    private final Arena arena = Arena.ofConfined();
    private final MemorySegment origin = arena.allocate(I64, 3);
    private final MemorySegment corners;
    private final ShaderProgram[] programs;
    private final int[] textures;
    private MemorySegment columns;

    /** @param texels a side of every grid */
    public ColumnCache(int texels, List<Grid> grids, List<Pass> passes) {
        VolumeInputs.requireGl();
        corners = arena.allocate(F32, 2L * Math.max(grids.size(), 1));
        List<Target> targets = passes.stream().flatMap(p -> p.targets().stream()).toList();
        try (Arena call = Arena.ofConfined()) {
            MemorySegment modules = call.allocate(ADDR, Math.max(passes.size(), 1));
            MemorySegment targetRecords = call.allocate(16L * Math.max(targets.size(), 1), 4);
            int t = 0;
            for (int p = 0; p < passes.size(); p++) {
                modules.setAtIndex(ADDR, p, call.allocateFrom(passes.get(p).module()));
                for (Target target : passes.get(p).targets()) {
                    targetRecords.setAtIndex(I32, 4L * t, p);
                    targetRecords.setAtIndex(I32, 4L * t + 1, target.format().ordinal());
                    targetRecords.setAtIndex(I32, 4L * t + 2, target.maxLevel());
                    targetRecords.setAtIndex(I32, 4L * t + 3, target.unit());
                    t++;
                }
            }
            MemorySegment gridRecords = call.allocate(12L * Math.max(grids.size(), 1), 4);
            for (int g = 0; g < grids.size(); g++) {
                gridRecords.setAtIndex(F32, 3L * g, grids.get(g).texel());
                gridRecords.setAtIndex(I32, 3L * g + 1, grids.get(g).snap());
                gridRecords.setAtIndex(I32, 3L * g + 2, grids.get(g).every());
            }
            MemorySegment desc = call.allocate(56, 8);
            desc.setAtIndex(ADDR, 0, call.allocateFrom(VolumeSources.stage(VolumeSources.VERTEX)));
            desc.setAtIndex(ADDR, 1, call.allocateFrom(VolumeSources.stage(STAGE)));
            desc.setAtIndex(ADDR, 2, modules);
            desc.setAtIndex(ADDR, 3, targetRecords);
            desc.setAtIndex(ADDR, 4, gridRecords);
            desc.setAtIndex(I32, 10, passes.size());
            desc.setAtIndex(I32, 11, targets.size());
            desc.setAtIndex(I32, 12, grids.size());
            desc.setAtIndex(I32, 13, texels);
            columns = VolumeInputs.made((MemorySegment) CREATE.invokeExact(desc));
            MemorySegment names = call.allocate(I32, Math.max(passes.size(), targets.size()));
            check((int) PROGRAMS.invokeExact(columns, names, passes.size()));
            programs = new ShaderProgram[passes.size()];
            for (int p = 0; p < programs.length; p++) programs[p] = ShaderProgram.adopt(names.getAtIndex(I32, p));
            check((int) TEXTURES.invokeExact(columns, names, targets.size()));
            textures = names.asSlice(0, 4L * targets.size()).toArray(I32);
        } catch (Throwable t) {
            arena.close();
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Centres the grids on a render-space column for this frame, measured from the current {@link RenderOrigin}.
     *
     * @return the grids {@link #draw} will draw, bit {@code i} for grid {@code i}
     */
    public int place(float centerX, float centerZ) {
        origin.setAtIndex(I64, 0, RenderOrigin.blockX());
        origin.setAtIndex(I64, 1, RenderOrigin.blockY());
        origin.setAtIndex(I64, 2, RenderOrigin.blockZ());
        try {
            return check((int) PLACE.invokeExact(live(columns), origin, centerX, centerZ, corners));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Render-space x of the corner of grid {@code grid}'s texel (0, 0), as of the last {@link #place}. */
    public float cornerX(int grid) {
        return corners.getAtIndex(F32, 2L * grid);
    }

    public float cornerZ(int grid) {
        return corners.getAtIndex(F32, 2L * grid + 1);
    }

    /** Pass {@code pass}'s program, for its module's uniforms (they keep their values between frames). */
    public ShaderProgram program(int pass) {
        return programs[pass];
    }

    /** Resolves the columns; once per {@link #place}. */
    public void draw() {
        try {
            check((int) DRAW.invokeExact(live(columns)));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** GL texture of target {@code target}, counted over all passes. */
    public int texture(int target) {
        return textures[target];
    }

    public long gpuBytes() {
        return VolumeInputs.gpuBytes(GPU_BYTES, columns);
    }

    @Override
    public void close() {
        if (columns == null) return;
        VolumeInputs.destroy(DESTROY, columns);
        columns = null;
        arena.close();
    }
}
