package com.openmason.engine.ui.data;

import com.openmason.engine.ui.abi.UiDataAbi;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.runtime.Wire;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.ref.Cleaner;
import java.util.function.Consumer;
import java.util.function.LongSupplier;

/** The binding of the host's side of UI data ({@code mud_*}, mason/ui_data.h). */
final class NativeData {

    private static final int ERR_ARG = UiDataAbi.MUD_ERR_ARG;
    private static final int ERR_RANGE = UiDataAbi.MUD_ERR_RANGE;

    static final AddressLayout ADDR = ValueLayout.ADDRESS;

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
        UiDataAbi.API.require();
    }

    // ── calls ───────────────────────────────────────────────────────────────

    /** A call that takes one encoded value, or returns one. */
    @FunctionalInterface
    interface ValueCall {
        long run(MemorySegment value, long length, MemorySegment out);
    }

    /** Runs a call. @return its answer, 0 or more; a failure is thrown with its message */
    static long down(LongSupplier call) {
        NativeCalls.enter();
        try {
            return checked(call.getAsLong());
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
        return UiDataAbi.mud_last_error().reinterpret(Long.MAX_VALUE).getString(0);
    }

    // ── objects ─────────────────────────────────────────────────────────────

    /** Closes {@code address} once {@code owner} is unreachable, then runs {@code after}. */
    static MemorySegment own(Object owner, MemorySegment address, Consumer<MemorySegment> close, Runnable after) {
        CLEANER.register(owner, () -> {
            close.accept(address);
            after.run();
        });
        return address;
    }

    /** @param setup {@code [type, state]}, or {@code [type]} for a collection */
    static MemorySegment openSource(DataSource owner, UiValue setup) {
        require();
        Buffers b = BUFFERS.get();
        b.codec.encode(setup);
        MemorySegment address = UiDataAbi.mud_source_open(b.codec.segment(), b.codec.length());
        if (address.equals(MemorySegment.NULL)) {
            throw new IllegalArgumentException(lastError());
        }
        return own(owner, address, UiDataAbi::mud_source_close, () -> { });
    }

    static String typeProblem(UiValue type, UiValue value) {
        return ask(Wire.array(type, value),
            (in, length, out) -> UiDataAbi.mud_type_problem(in, length, out)) instanceof UiValue.Str s ? s.value() : null;
    }
}
