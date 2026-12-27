package com.openmason.engine.ui.runtime;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.MasonPaint;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Map;

/**
 * The native UI runtime's binding ({@code mui_*}, mason/ui.h, OpenMason #5): one document instance. Structured data
 * crosses as {@link UiValue}s in the encoding Lua values use. UI thread only.
 */
public final class NativeUi implements AutoCloseable {

    /** Answers what the runtime asks (mason/ui.h lists the questions); null or {@link UiValue#NULL} for nothing. */
    @FunctionalInterface
    public interface Host {
        UiValue ask(String question, UiValue about);
    }

    /** Must equal {@code MUI_ABI_VERSION}. */
    private static final int EXPECTED_ABI = 3;
    private static final int ERR_ARG = -1;

    private static final Logger LOGGER = LoggerFactory.getLogger(NativeUi.class);
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    private static final MethodHandle ABI = MasonPaint.function("mui_abi_version", I32);
    private static final MethodHandle LAST_ERROR = MasonPaint.function("mui_last_error", ADDR);
    private static final MethodHandle OPEN = MasonPaint.function("mui_open", ADDR, ADDR, I64, ADDR);
    private static final MethodHandle CLOSE = MasonPaint.function("mui_close", null, ADDR);
    private static final MethodHandle FRAME = MasonPaint.function("mui_frame", I32, ADDR, ValueLayout.JAVA_DOUBLE);
    private static final MethodHandle LAYOUT = MasonPaint.function("mui_layout", I32, ADDR, F32, F32, F32, F32);
    private static final MethodHandle PREPARE = MasonPaint.function("mui_prepare", I32, ADDR);
    private static final MethodHandle PAINT = MasonPaint.function("mui_paint", I32, ADDR, ADDR, F32);
    private static final MethodHandle SCRIPT_ERROR =
        MasonPaint.function("mui_script_error", ADDR, ADDR, I64, ADDR);
    private static final MethodHandle CALL = MasonPaint.function("mui_call", I64, ADDR, ADDR, ADDR, I64, ADDR);

    private static final Map<String, MemorySegment> OPERATIONS = new HashMap<>(); // names as C strings

    private final Host host;
    private final Arena arena = Arena.ofShared();
    private final MemorySegment result = arena.allocate(ADDR);
    private final ValueCodec in = new ValueCodec(arena);
    private final ValueCodec answer = new ValueCodec(arena);
    private MemorySegment address;
    private int depth; // of native calls on the stack
    private boolean closeWanted;
    private Error thrown; // by the host, below native code

    /** @throws IllegalStateException when the native library is missing or of another build */
    public static void require() {
        if (!MasonPaint.isAvailable()) {
            throw new IllegalStateException("the native UI is unavailable: " + MasonPaint.unavailableReason());
        }
        int abi;
        try {
            abi = (int) ABI.invokeExact();
        } catch (Throwable t) {
            throw rethrow(t);
        }
        if (abi != EXPECTED_ABI) {
            throw new IllegalStateException("native UI ABI " + abi + ", expected " + EXPECTED_ABI + "; rebuild it");
        }
    }

    /** Why {@code source} is not valid Lua, as {@code chunk:line: message}; null when it is. */
    public static String scriptError(String source, String chunk) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment bytes = a.allocateFrom(source);
            MemorySegment error = (MemorySegment) SCRIPT_ERROR.invokeExact(bytes, bytes.byteSize() - 1,
                a.allocateFrom(chunk));
            return error.equals(MemorySegment.NULL) ? null : error.reinterpret(Long.MAX_VALUE).getString(0);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    NativeUi(UiValue setup, Host host) {
        this.host = host;
        try {
            require();
            MemorySegment callbacks = arena.allocate(MemoryLayout.structLayout(ADDR, ADDR));
            FunctionDescriptor ask = FunctionDescriptor.of(I64, ADDR, ADDR, ADDR, I64, ADDR);
            callbacks.setAtIndex(ADDR, 1, Linker.nativeLinker().upcallStub(
                MethodHandles.lookup().bind(this, "ask", ask.toMethodType()), ask, arena));
            in.encode(setup);
            address = (MemorySegment) OPEN.invokeExact(in.segment(), in.length(), callbacks);
        } catch (Throwable t) {
            arena.close();
            throw rethrow(t);
        }
        if (address.equals(MemorySegment.NULL)) {
            arena.close();
            throw new IllegalArgumentException(lastError());
        }
    }

    @FunctionalInterface
    private interface Downcall {
        long run() throws Throwable;
    }

    private long down(Downcall call) {
        if (address == null) {
            throw new IllegalStateException("the document is closed");
        }
        depth++;
        long rc;
        try {
            rc = call.run();
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            depth--;
        }
        if (depth == 0 && thrown != null) {
            Error e = thrown;
            thrown = null;
            throw e;
        }
        if (rc == ERR_ARG) {
            throw new IllegalArgumentException(lastError());
        }
        if (rc < 0) {
            throw new IllegalStateException(lastError());
        }
        return rc;
    }

    /** Time passes: input timers, then animations. Before {@link #layout}, once per host frame. */
    void frame(double seconds) {
        down(() -> (int) FRAME.invokeExact(address, seconds));
        closeIfWanted();
    }

    void layout(UiMetrics m) {
        down(() -> (int) LAYOUT.invokeExact(address, m.viewportWidth(), m.viewportHeight(), m.uiScale(), m.pixelRatio()));
        closeIfWanted();
    }

    /** Draw providers do their GL work, before the frame's surface is begun. */
    void prepare() {
        down(() -> (int) PREPARE.invokeExact(address));
        closeIfWanted();
    }

    void paint(Canvas canvas, float tooltipScale) {
        down(() -> (int) PAINT.invokeExact(address, canvas.surfaceAddress(), tooltipScale));
        closeIfWanted();
    }

    /** Operation {@code op} (native/paint/src/ui_abi.cpp) with positional arguments. */
    public UiValue call(String op, UiValue... args) {
        MemorySegment name = OPERATIONS.computeIfAbsent(op, o -> Arena.global().allocateFrom(o));
        in.encode(args.length == 0 ? UiValue.NULL : new UiValue.Arr(Arrays.asList(args)));
        long length = down(() -> (long) CALL.invokeExact(address, name, in.segment(), in.length(), result));
        UiValue v = ValueCodec.decode(result.get(ADDR, 0), length);
        closeIfWanted();
        return v;
    }

    boolean isClosed() {
        return address == null || closeWanted;
    }

    /** A document may close itself from a handler: then it goes when the call it is in returns. */
    @Override
    public void close() {
        closeWanted = address != null;
        closeIfWanted();
    }

    private void closeIfWanted() {
        if (!closeWanted || depth > 0) {
            return;
        }
        closeWanted = false;
        try {
            CLOSE.invokeExact(address);
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            address = null;
            arena.close();
        }
    }

    /** What the runtime asks; nothing may throw through native code. */
    @SuppressWarnings("unused") // the upcall
    private long ask(MemorySegment user, MemorySegment question, MemorySegment about, long length, MemorySegment out) {
        String q = question.reinterpret(Long.MAX_VALUE).getString(0);
        try {
            UiValue v = host.ask(q, ValueCodec.decode(about, length));
            if (v == null || v instanceof UiValue.Null) {
                return 0;
            }
            answer.encode(v);
            out.reinterpret(ADDR.byteSize()).set(ADDR, 0, answer.segment());
            return answer.length();
        } catch (RuntimeException e) {
            LOGGER.error("UI host question '{}' failed", q, e);
        } catch (Error e) {
            thrown = e;
        }
        return 0;
    }

    private static String lastError() {
        try {
            return ((MemorySegment) LAST_ERROR.invokeExact()).reinterpret(Long.MAX_VALUE).getString(0);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private static RuntimeException rethrow(Throwable t) {
        if (t instanceof Error e) {
            throw e;
        }
        return t instanceof RuntimeException r ? r : new IllegalStateException(t);
    }
}
