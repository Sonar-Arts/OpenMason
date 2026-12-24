package com.openmason.engine.rendering.particles;

import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * The FX graph's second backend, code side (OM #100): one {@link CompiledEffect} in, the GLSL compute kernels that
 * spawn, simulate and cull it out. The generator is native ({@code mason/particle_gpu.h}, {@code mpg_*}: what the
 * kernels do and in which order a frame runs them); this class hands it the compiled effect and names the layout of
 * the buffers {@link ParticleGpuBackend} shares with the kernels. GL-free.
 */
final class ParticleGpuCodegen {

    /** Must equal {@code MPG_ABI_VERSION} in particle_gpu.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    // The constants below are particle_gpu.h's.

    /** Threads per workgroup of the per-particle kernels. */
    static final int LOCAL = 64;
    /** Elements one {@code sort_local} workgroup sorts in shared memory (2 per thread). */
    static final int SORT_BLOCK = 1024;
    /** Events a pool can write per frame at first; grows (×2 steps) when a frame overflows it. */
    static final int EVENT_CAPACITY = 1024;
    static final int MAX_EVENT_CAPACITY = 1 << 16;

    // ---- ctl: per-pool i32 counters ----
    static final int C_DEAD = 0, C_IN = 1, C_OUT = 2, C_BEHIND = 3, C_FRONT = 4, C_EVENTS = 5, C_DROPPED = 6,
            C_SIZE = 8;
    // ---- args: per-pool u32 indirect commands ----
    static final int A_SIM = 0, A_SUB = 3, A_PACK = 6, A_DRAW_BEHIND = 9, A_DRAW_FRONT = 13, A_SIZE = 17;
    // ---- mctl/margs: the merged sort's counters and draw commands ----
    static final int M_COUNT = 0, M_BEHIND = 1, M_SIZE = 4;
    static final int MA_DRAW_BEHIND = 0, MA_DRAW_FRONT = 4, MA_SIZE = 8;
    /** Words of one Particle (12 floats, tint, owner, seed, frame) before the custom attributes. */
    static final int PARTICLE_BASE_WORDS = 16;
    static final int SPAWN_WORDS = 20;
    static final int EVENT_WORDS = 8;
    static final int SUBSPAWN_WORDS = 8;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final NativeApi API = NativeApi.open("Mason particle kernels", "mpg_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mpg_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle OP_LENGTH = API.function("mpg_op_length", FunctionDescriptor.of(I32, I32));
    private static final MethodHandle SOURCE = API.function("mpg_source", FunctionDescriptor.of(ADDR, ADDR, ADDR));
    private static final MethodHandle MERGED = API.function("mpg_merged_source", FunctionDescriptor.of(ADDR, ADDR));

    private ParticleGpuCodegen() {
    }

    /**
     * The GLSL of one kernel of the effect's pool: {@code reset}, {@code prep_sim}, {@code simulate}, {@code spawn},
     * {@code prep_sub}, {@code subspawn}, {@code prep_pack}, {@code pack} or {@code prep_draw}.
     *
     * @throws IllegalArgumentException for what the GPU backend cannot run
     */
    static String source(CompiledEffect e, String kernel) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment effect = new Packer(arena).effect(e), name = arena.allocateFrom(kernel);
            return text((MemorySegment) SOURCE.invokeExact(effect, name));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * The GLSL of one kernel of the system-wide back-to-front sort: {@code merged_begin}, {@code cpu_keys},
     * {@code sort_pad}, {@code sort_local}, {@code sort_global}, {@code gather} or {@code merged_draw}.
     */
    static String mergedSource(String kernel) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment name = arena.allocateFrom(kernel);
            return text((MemorySegment) MERGED.invokeExact(name));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** True when the effect must be drawn back to front (some alpha blending): the system then merges and sorts. */
    static boolean sorted(CompiledEffect e) {
        return e.additive < 1f;
    }

    static int particleWords(CompiledEffect e) {
        return PARTICLE_BASE_WORDS + e.customDefaults.length;
    }

    /** Uniform vec4s carrying the frame codes (4 per vec4). */
    static int frameVec4s(CompiledEffect e) {
        return Math.max(1, (e.frameCount + 3) / 4);
    }

    /** Ints the native generator reads for an {@link FxVm} opcode, 0 for one it does not know (tests). */
    static int nativeOpLength(int opcode) {
        API.require();
        try {
            return (int) OP_LENGTH.invokeExact(opcode);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static String text(MemorySegment source) throws Throwable {
        String glsl = NativeApi.text(source);
        if (glsl == null) throw new IllegalArgumentException(NativeApi.text((MemorySegment) LAST_ERROR.invokeExact()));
        return glsl;
    }

    /** Writes {@code mpg_effect} and {@code mpg_program}, field after field in the header's order. */
    private static final class Packer {
        private final Arena arena;
        private MemorySegment out;
        private long at;

        Packer(Arena arena) {
            this.arena = arena;
        }

        MemorySegment effect(CompiledEffect e) {
            MemorySegment update = program(e.updateProgram), spawn = program(e.spawnProgram);
            boolean stretched = e.orientation == ParticleEffect.Orientation.VELOCITY.ordinal();
            out = arena.allocate(512, 8);
            at = 0;
            put(arena.allocateFrom(e.source.name()));
            put(floats(e.colorT)).put(floats(e.colorV)).put(floats(e.sizeT)).put(floats(e.sizeV));
            put(ints(e.subTrigger)).put(ints(e.subCount)).put(floats(e.subRate)).put(floats(e.subInherit));
            put(floats(e.customDefaults)).put(update).put(spawn);
            put(e.colorT.length).put(e.sizeT == null ? 0 : e.sizeT.length).put(e.subTrigger.length)
                    .put(e.customDefaults.length).put(e.gpuCapacity).put(e.shape.ordinal());
            put(e.radius).put(e.halfX).put(e.halfY).put(e.halfZ).put(e.dirX).put(e.dirY).put(e.dirZ).put(e.cosSpread);
            put(e.speedMin).put(e.speedSpan).put(e.lifeMin).put(e.lifeSpan);
            put(e.startSizeMin).put(e.startSizeSpan).put(e.endSizeMin).put(e.endSizeSpan);
            put(e.rotMin).put(e.rotSpan).put(e.spinMin).put(e.spinSpan).put(e.colorJitter);
            put(e.fadeIn).put(e.fadeOut).put(e.invFadeIn).put(e.invFadeOut).put(e.additive).put(e.softness).put(e.stretch);
            put(stretched ? 1 : 0).put((e.emissive ? ParticleVertexFormat.FLAG_EMISSIVE : 0)
                    | (e.orientation << ParticleVertexFormat.ORIENTATION_SHIFT));
            put(e.textured ? 1 : 0).put(e.animate ? 1 : 0).put(e.frameCount).put(e.frames[0]).put(e.collides ? 1 : 0);
            put(e.bounce).put(e.friction).put(ParticleSystem.COLLISION_STEP).put(ParticleSystem.IMPACT_SPEED);
            return out;
        }

        private MemorySegment program(FxProgram p) {
            if (p == null) return MemorySegment.NULL;
            int[] lengths = new int[p.curves.length];
            int total = 0;
            for (int c = 0; c < lengths.length; c++) total += lengths[c] = p.curves[c].length;
            float[] keys = new float[total];
            for (int c = 0, k = 0; c < lengths.length; k += lengths[c++]) {
                System.arraycopy(p.curves[c], 0, keys, k, lengths[c]);
            }
            out = arena.allocate(64, 8);
            at = 0;
            put(ints(p.uniformCode)).put(ints(p.laneCode)).put(floats(p.constants)).put(floats(keys)).put(ints(lengths));
            put(p.uniformCode.length).put(p.laneCode.length).put(p.constants.length).put(lengths.length)
                    .put(p.uniformRegisters).put(p.laneRegisters);
            return out;
        }

        private MemorySegment ints(int[] values) {
            return arena.allocateFrom(I32, values);
        }

        private MemorySegment floats(float[] values) {
            return values == null ? MemorySegment.NULL : arena.allocateFrom(F32, values);
        }

        private Packer put(MemorySegment address) {
            out.set(ADDR, at, address);
            at += 8;
            return this;
        }

        private Packer put(int value) {
            out.set(I32, at, value);
            at += 4;
            return this;
        }

        private Packer put(float value) {
            out.set(F32, at, value);
            at += 4;
            return this;
        }
    }
}
