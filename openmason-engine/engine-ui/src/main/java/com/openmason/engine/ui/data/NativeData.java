package com.openmason.engine.ui.data;

import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.runtime.Wire;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.ref.Cleaner;

/** The binding of the host's side of UI data ({@code mud_*}, mason/ui_data.h). */
final class NativeData {

    /** Must equal {@code MUD_ABI_VERSION}. */
    private static final int EXPECTED_ABI = 1;
    private static final int ERR_ARG = -1;
    private static final int ERR_RANGE = -3;

    static final AddressLayout ADDR = ValueLayout.ADDRESS;
    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;

    private static final MethodHandle ABI = MasonPaint.function("mud_abi_version", I32);
    private static final MethodHandle LAST_ERROR = MasonPaint.function("mud_last_error", ADDR);
    static final MethodHandle OPEN = MasonPaint.function("mud_open", ADDR, ADDR, ADDR);
    static final MethodHandle CLOSE = MasonPaint.function("mud_close", null, ADDR);
    static final MethodHandle DRAIN = MasonPaint.function("mud_drain", I32, ADDR);
    static final MethodHandle POST_TASK = MasonPaint.function("mud_post_task", I32, ADDR, I64);
    static final MethodHandle CALL = MasonPaint.function("mud_call", I64, ADDR, ADDR, ADDR, I64, ADDR);
    private static final MethodHandle SOURCE_OPEN = MasonPaint.function("mud_source_open", ADDR, ADDR, I64);
    private static final MethodHandle SOURCE_CLOSE = MasonPaint.function("mud_source_close", null, ADDR);
    static final MethodHandle SET = MasonPaint.function("mud_set", I32, ADDR, ADDR, I64);
    static final MethodHandle POST = MasonPaint.function("mud_post", I32, ADDR, ADDR, I64);
    static final MethodHandle EDIT = MasonPaint.function("mud_edit", I32, ADDR, ADDR, I64);
    static final MethodHandle STATE = MasonPaint.function("mud_state", I64, ADDR, ADDR);
    static final MethodHandle ITEMS = MasonPaint.function("mud_items", I64, ADDR, ADDR);
    static final MethodHandle OBSERVERS = MasonPaint.function("mud_observers", I32, ADDR);
    private static final MethodHandle TYPE_PROBLEM = MasonPaint.function("mud_type_problem", I64, ADDR, I64, ADDR);

    private static final Cleaner CLEANER = Cleaner.create();

    /** What a thread encodes into. Native code has read it before it calls back, so nested calls share it. */
    private static final class Buffers {
        final ValueCodec codec = new ValueCodec(Arena.ofAuto());
        final MemorySegment out = Arena.ofAuto().allocate(ADDR);
    }

    private static final ThreadLocal<Buffers> BUFFERS = ThreadLocal.withInitial(Buffers::new);

    private NativeData() {
    }

    /** @throws IllegalStateException when the native library is missing or of another build */
    static void require() {
        if (!MasonPaint.isAvailable()) {
            throw new IllegalStateException("the native UI is unavailable: " + MasonPaint.unavailableReason());
        }
        long abi = run(() -> (int) ABI.invokeExact());
        if (abi != EXPECTED_ABI) {
            throw new IllegalStateException("native UI data ABI " + abi + ", expected " + EXPECTED_ABI + "; rebuild it");
        }
    }

    // ── calls ───────────────────────────────────────────────────────────────

    @FunctionalInterface
    interface Call {
        long run() throws Throwable;
    }

    /** A call that takes one encoded value, or returns one. */
    @FunctionalInterface
    interface ValueCall {
        long run(MemorySegment value, long length, MemorySegment out) throws Throwable;
    }

    /** Runs a call that cannot come back to Java. */
    private static long run(Call call) {
        try {
            return call.run();
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Runs a call. @return its answer, 0 or more; a failure is thrown with its message */
    static long down(Call call) {
        NativeCalls.enter();
        try {
            return checked(run(call));
        } finally {
            NativeCalls.leave();
        }
    }

    static long down(UiValue in, ValueCall call) {
        Buffers b = BUFFERS.get();
        b.codec.encode(in);
        return down(() -> call.run(b.codec.segment(), b.codec.length(), b.out));
    }

    /** As {@link #down}, for a call that answers with a value. */
    static UiValue ask(UiValue in, ValueCall call) {
        NativeCalls.enter();
        try { // the answer is read before anything that waited may call again
            long length = down(in, call);
            return ValueCodec.decode(BUFFERS.get().out.get(ADDR, 0), length);
        } finally {
            NativeCalls.leave();
        }
    }

    /** Writes what an upcall answers; null for nothing. */
    static long answer(UiValue value, MemorySegment out) {
        if (value == null || value instanceof UiValue.Null) {
            return 0;
        }
        ValueCodec codec = BUFFERS.get().codec;
        codec.encode(value);
        out.reinterpret(ADDR.byteSize()).set(ADDR, 0, codec.segment());
        return codec.length();
    }

    private static long checked(long rc) {
        if (rc >= 0) {
            return rc;
        }
        String message = lastError();
        throw rc == ERR_ARG ? new IllegalArgumentException(message)
            : rc == ERR_RANGE ? new IndexOutOfBoundsException(message) : new IllegalStateException(message);
    }

    private static String lastError() {
        try {
            return ((MemorySegment) LAST_ERROR.invokeExact()).reinterpret(Long.MAX_VALUE).getString(0);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof Error e) {
            throw e;
        }
        return t instanceof RuntimeException r ? r : new IllegalStateException(t);
    }

    // ── objects ─────────────────────────────────────────────────────────────

    /** Closes {@code address} once {@code owner} is unreachable, then runs {@code after}. */
    static MemorySegment own(Object owner, MemorySegment address, MethodHandle close, Runnable after) {
        CLEANER.register(owner, () -> {
            try {
                close.invokeExact(address);
            } catch (Throwable t) {
                throw rethrow(t);
            }
            after.run();
        });
        return address;
    }

    /** @param setup {@code [type, state]}, or {@code [type]} for a collection */
    static MemorySegment openSource(DataSource owner, UiValue setup) {
        require();
        Buffers b = BUFFERS.get();
        b.codec.encode(setup);
        MemorySegment address;
        try {
            address = (MemorySegment) SOURCE_OPEN.invokeExact(b.codec.segment(), b.codec.length());
        } catch (Throwable t) {
            throw rethrow(t);
        }
        if (address.equals(MemorySegment.NULL)) {
            throw new IllegalArgumentException(lastError());
        }
        return own(owner, address, SOURCE_CLOSE, () -> { });
    }

    static String typeProblem(UiValue type, UiValue value) {
        return ask(Wire.array(type, value),
            (in, length, out) -> (long) TYPE_PROBLEM.invokeExact(in, length, out)) instanceof UiValue.Str s ? s.value() : null;
    }
}
