package com.openmason.engine.vram;

import com.openmason.engine.abi.VramAbi;
import com.openmason.engine.abi.VramAbi.mvr_arena;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;
import org.lwjgl.opengl.GL;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * How much GPU memory the engine's mesh arenas take and what share of the card they may use: the FFM binding of the
 * native policy ({@code mason/vram.h}, {@code mvr_*}), which holds the numbers and the reasons for them.
 *
 * <p>{@link #detect} asks the driver how large the card is, once, with the GL context current; until then the 6 GiB
 * minimum is assumed. Budgets only account ({@link #pressure}); nothing is refused for being over one.
 */
public final class VramPolicy {

    /** What an arena holds, in the native order ({@code MVR_*}). */
    public enum Pool {
        /** Near terrain regions. */
        CUBE_MESH,
        /** Near water regions. */
        CUBE_WATER,
        /** Near regions of blocks that are not cubes. */
        CUBE_STAMP,
        /** Far terrain regions, their sea sheets included. */
        LOD_TERRAIN,
        /** The persistent upload ring: its budget is its size, and it has no arena. */
        STAGING
    }

    /** Budgets in bytes; {@code softBytes} is where pressure reaches 1. */
    public record Budget(long deviceBytes, long softBytes, long[] poolBytes) {
    }

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;

    private static final NativeApi API = VramAbi.API;

    private static volatile Budget budget;

    private VramPolicy() {
    }

    /** Takes the budgets from the current context's card. Returns its dedicated bytes, 0 when unknown. */
    public static long detect() {
        API.require();
        GL.getCapabilities(); // throws without a context
        CendaRender.requireGl();
        long bytes = VramAbi.mvr_detect();
        budget = budgetFor(bytes);
        return bytes;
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
            check(VramAbi.mvr_budget_for(dedicatedBytes, out));
            long[] each = new long[pools];
            for (int i = 0; i < pools; i++) each[i] = out.getAtIndex(I64, 2 + i);
            return new Budget(out.getAtIndex(I64, 0), out.getAtIndex(I64, 1), each);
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
            check(VramAbi.mvr_pool_arena(pool.ordinal(), out));
            return policy(out);
        }
    }

    /** The policy of an arena created with explicit sizes: plain copy growth, never trimmed. */
    public static VramArenaPolicy plainArena() {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(48, 8);
            check(VramAbi.mvr_plain_arena(out));
            return policy(out);
        }
    }

    /** Capacity for an arena that must hold {@code needed} elements in all. */
    public static long grown(long needed, long capacity, double factor, double reserve, int align) {
        return VramAbi.mvr_grown(needed, capacity, factor, reserve, align);
    }

    /** {@link #grown} for an arena that grows in place: the added tail alone holds the {@code length} asked for. */
    public static long grownInPlace(long grown, long capacity, long length, double reserve, int align) {
        return VramAbi.mvr_grown_in_place(grown, capacity, length, reserve, align);
    }

    /** Capacity to shrink to, or -1 to leave the arena alone. */
    public static long trimmed(long used, long capacity, long initial, double trim, double reserve, int align) {
        return VramAbi.mvr_trimmed(used, capacity, initial, trim, reserve, align);
    }

    private static VramArenaPolicy policy(MemorySegment s) {
        return new VramArenaPolicy(mvr_arena.get_vertex_bytes(s), mvr_arena.get_index_bytes(s), mvr_arena.get_growth(s), mvr_arena.get_reserve(s), mvr_arena.get_align(s),
            mvr_arena.get_trim(s), mvr_arena.get_sparse(s) != 0);
    }

    private static void check(int result) {
        if (result != 0) throw new IllegalArgumentException("not a pool with an arena");
    }
}
