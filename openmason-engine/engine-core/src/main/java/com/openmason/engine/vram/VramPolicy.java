package com.openmason.engine.vram;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;
import org.lwjgl.opengl.GL;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * How much GPU memory the engine's mesh arenas take and what share of the card they may use: the FFM binding of the
 * native policy ({@code mason/vram.h}, {@code mvr_*}), which holds the numbers and the reasons for them.
 *
 * <p>{@link #detect} asks the driver how large the card is, once, with the GL context current; until then the 6 GiB
 * minimum is assumed. Budgets only account ({@link #pressure}); nothing is refused for being over one.
 */
public final class VramPolicy {

    /** Must equal {@code MVR_ABI_VERSION} in vram.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    /** What an arena holds, in the native order ({@code MVR_*}). */
    public enum Pool {
        /** Near terrain regions. */
        CUBE_MESH,
        /** Near water regions. */
        CUBE_WATER,
        /** Near regions of blocks that are not cubes. */
        CUBE_STAMP,
        /** Far terrain regions. */
        LOD_TERRAIN,
        /** Far sea sheets. */
        LOD_WATER,
        /** The persistent upload ring: its budget is its size, and it has no arena. */
        STAGING
    }

    /** Budgets in bytes; {@code softBytes} is where pressure reaches 1. */
    public record Budget(long deviceBytes, long softBytes, long[] poolBytes) {
    }

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final NativeApi API = NativeApi.open("Mason VRAM policy", "mvr_abi_version", EXPECTED_ABI);
    private static final MethodHandle POOL_ARENA = API.function("mvr_pool_arena", FunctionDescriptor.of(I32, I32, ADDR));
    private static final MethodHandle PLAIN_ARENA = API.function("mvr_plain_arena", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle BUDGET_FOR = API.function("mvr_budget_for", FunctionDescriptor.of(I32, I64, ADDR));
    private static final MethodHandle DETECT = API.function("mvr_detect", FunctionDescriptor.of(I64));
    private static final MethodHandle GROWN = API.function("mvr_grown",
        FunctionDescriptor.of(I64, I64, I64, F64, F64, I32));
    private static final MethodHandle GROWN_IN_PLACE = API.function("mvr_grown_in_place",
        FunctionDescriptor.of(I64, I64, I64, I64, F64, I32));
    private static final MethodHandle TRIMMED = API.function("mvr_trimmed",
        FunctionDescriptor.of(I64, I64, I64, I64, F64, F64, I32));

    private static volatile Budget budget;

    private VramPolicy() {
    }

    /** Takes the budgets from the current context's card. Returns its dedicated bytes, 0 when unknown. */
    public static long detect() {
        API.require();
        GL.getCapabilities(); // throws without a context
        CendaRender.requireGl();
        try {
            long bytes = (long) DETECT.invokeExact();
            budget = budgetFor(bytes);
            return bytes;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The budgets in force. */
    public static Budget budget() {
        Budget b = budget;
        if (b == null) budget = b = budgetFor(0);
        return b;
    }

    /** The budgets for a card with {@code dedicatedBytes} of memory (0 = unknown). */
    public static Budget budgetFor(long dedicatedBytes) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            int pools = Pool.values().length;
            MemorySegment out = arena.allocate(I64, 2 + pools);
            check((int) BUDGET_FOR.invokeExact(dedicatedBytes, out));
            long[] each = new long[pools];
            for (int i = 0; i < pools; i++) each[i] = out.getAtIndex(I64, 2 + i);
            return new Budget(out.getAtIndex(I64, 0), out.getAtIndex(I64, 1), each);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public static long budgetBytes(Pool pool) {
        return budget().poolBytes()[pool.ordinal()];
    }

    /** Tracked GPU bytes over the soft budget. */
    public static double pressure() {
        return (double) GpuMemoryTracker.getInstance().getTotalBytes() / budget().softBytes();
    }

    /** The arena policy of {@code pool}; {@link Pool#STAGING} has none. */
    public static VramArenaPolicy arena(Pool pool) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(48, 8);
            check((int) POOL_ARENA.invokeExact(pool.ordinal(), out));
            return policy(out);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The policy of an arena created with explicit sizes: plain copy growth, never trimmed. */
    public static VramArenaPolicy plainArena() {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(48, 8);
            check((int) PLAIN_ARENA.invokeExact(out));
            return policy(out);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Capacity for an arena that must hold {@code needed} elements in all. */
    public static long grown(long needed, long capacity, double factor, double reserve, int align) {
        try {
            return (long) GROWN.invokeExact(needed, capacity, factor, reserve, align);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** {@link #grown} for an arena that grows in place: the added tail alone holds the {@code length} asked for. */
    public static long grownInPlace(long grown, long capacity, long length, double reserve, int align) {
        try {
            return (long) GROWN_IN_PLACE.invokeExact(grown, capacity, length, reserve, align);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Capacity to shrink to, or -1 to leave the arena alone. */
    public static long trimmed(long used, long capacity, long initial, double trim, double reserve, int align) {
        try {
            return (long) TRIMMED.invokeExact(used, capacity, initial, trim, reserve, align);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static VramArenaPolicy policy(MemorySegment s) {
        return new VramArenaPolicy(s.get(I64, 0), s.get(I64, 8), s.get(F64, 16), s.get(F64, 24), s.get(I32, 40),
            s.get(F64, 32), s.get(I32, 44) != 0);
    }

    private static void check(int result) {
        if (result != 0) throw new IllegalArgumentException("not a pool with an arena");
    }
}
