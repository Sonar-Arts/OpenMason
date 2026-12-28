package com.openmason.engine.format.omui.io;

import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.UiVocabulary;
import com.openmason.engine.ui.paint.MasonPaint;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.lang.reflect.Type;
import java.util.Arrays;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/**
 * The native authoring core's binding ({@code mua_*}, mason/ui_author.h, OpenMason #201): UI documents as files. An
 * operation has a name, arguments and one answer, which cross as {@link WireCodec} has them. Any thread.
 */
public final class NativeAuthor {

    /** Must equal {@code MUA_ABI_VERSION}. */
    private static final int EXPECTED_ABI = 1;
    private static final int ERR_ARG = -1;
    private static final int ERR_FORMAT = -3;

    private static final AddressLayout ADDR = ValueLayout.ADDRESS;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;

    /** Answers what an operation asks while it runs; null for nothing. */
    @FunctionalInterface
    public interface Host {
        Object answer(String question, Encoded about) throws Exception;
    }

    /** What a question is about. */
    public record Encoded(MemorySegment bytes, long length) {
        public <T> T as(Type type) {
            return WireCodec.decode(bytes, length, type);
        }
    }

    private record Refusal(String what, List<UiDiagnostic> findings) {
    }

    /** A call that may be asked something. */
    private static final class Frame {
        final Host host;
        final Frame outer;
        final WireCodec answer;
        Throwable thrown;

        Frame(Host host, Frame outer, WireCodec answer) {
            this.host = host;
            this.outer = outer;
            this.answer = answer;
        }
    }

    private static final ThreadLocal<Frame> CURRENT = new ThreadLocal<>();
    private static final Map<String, MemorySegment> OPERATIONS = new ConcurrentHashMap<>(); // names as C strings

    private NativeAuthor() {
    }

    /** The library's functions, bound when first used. */
    private static final class Lib {
        static final MethodHandle CALL;
        static final MethodHandle LAST_LENGTH;
        static final MethodHandle LAST_ERROR;
        static final MemorySegment ASK;

        static {
            if (!MasonPaint.isAvailable()) {
                throw new IllegalStateException("the native UI is unavailable: " + MasonPaint.unavailableReason());
            }
            try {
                int abi = (int) MasonPaint.function("mua_abi_version", ValueLayout.JAVA_INT).invokeExact();
                if (abi != EXPECTED_ABI) {
                    throw new IllegalStateException("UI authoring ABI " + abi + ", expected " + EXPECTED_ABI
                        + "; rebuild it");
                }
                CALL = MasonPaint.function("mua_call", I64, ADDR, ADDR, I64, ADDR, ADDR, ADDR);
                LAST_LENGTH = MasonPaint.function("mua_last_length", I64);
                LAST_ERROR = MasonPaint.function("mua_last_error", ADDR);
                FunctionDescriptor ask = FunctionDescriptor.of(I64, ADDR, ADDR, ADDR, I64, ADDR);
                ASK = Linker.nativeLinker().upcallStub(MethodHandles.lookup().findStatic(NativeAuthor.class, "ask",
                    MethodType.methodType(long.class, MemorySegment.class, MemorySegment.class, MemorySegment.class,
                        long.class, MemorySegment.class)), ask, Arena.global());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }
    }

    /**
     * Runs an operation that can refuse a document.
     *
     * @param type what the answer is read as: a class, or a {@link java.lang.reflect.ParameterizedType}
     * @throws UiFormatException with every reason, when it refuses
     */
    public static <T> T call(Type type, String operation, Object... args) throws UiFormatException {
        return call(type, null, operation, args);
    }

    public static <T> T call(Type type, Host host, String operation, Object... args) throws UiFormatException {
        UiVocabulary.publish();
        MemorySegment name = OPERATIONS.computeIfAbsent(operation, o -> Arena.global().allocateFrom(o));
        try (Arena arena = Arena.ofConfined()) {
            WireCodec in = new WireCodec(arena).encode(Arrays.asList(args));
            MemorySegment out = arena.allocate(ADDR);
            Frame frame = host == null ? null : new Frame(host, CURRENT.get(), new WireCodec(arena));
            long length;
            if (frame == null) {
                length = (long) Lib.CALL.invokeExact(name, in.segment(), in.length(), MemorySegment.NULL,
                    MemorySegment.NULL, out);
            } else {
                CURRENT.set(frame);
                try {
                    length = (long) Lib.CALL.invokeExact(name, in.segment(), in.length(), Lib.ASK, MemorySegment.NULL,
                        out);
                } finally {
                    CURRENT.set(frame.outer);
                }
                if (frame.thrown != null) {
                    throw frame.thrown;
                }
            }
            if (length == ERR_FORMAT) {
                Refusal r = WireCodec.decode(out.get(ADDR, 0), (long) Lib.LAST_LENGTH.invokeExact(), Refusal.class);
                throw new UiFormatException(r.what(), r.findings());
            }
            if (length < 0) {
                String why = ((MemorySegment) Lib.LAST_ERROR.invokeExact()).reinterpret(Long.MAX_VALUE).getString(0);
                throw length == ERR_ARG ? new IllegalArgumentException(why) : new IllegalStateException(why);
            }
            return WireCodec.decode(out.get(ADDR, 0), length, type);
        } catch (UiFormatException e) {
            throw e;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Runs an operation that refuses nothing. */
    public static <T> T ask(Type type, String operation, Object... args) {
        try {
            return call(type, operation, args);
        } catch (UiFormatException e) {
            throw new IllegalStateException(e);
        }
    }

    /** What an operation could make of its input, and what is wrong with it. */
    private record Found<T>(T value, List<UiDiagnostic> diagnostics) {
    }

    /** Runs an operation that answers with a value, or none, and findings, which go to {@code d}. */
    public static <T> T find(Type type, UiDiagnostics d, String operation, Object... args) {
        Found<T> f = ask(WireTypes.of(Found.class, type), operation, args);
        d.addAll(f.diagnostics());
        return f.value();
    }

    /** What native code asks; nothing may throw through it. */
    @SuppressWarnings("unused") // the upcall
    private static long ask(MemorySegment user, MemorySegment question, MemorySegment about, long length,
                            MemorySegment out) {
        Frame frame = CURRENT.get();
        if (frame.thrown != null) {
            return 0;
        }
        try {
            Object answer = frame.host.answer(question.reinterpret(Long.MAX_VALUE).getString(0),
                new Encoded(about, length));
            if (answer == null) {
                return 0;
            }
            frame.answer.encode(answer);
            out.reinterpret(ADDR.byteSize()).set(ADDR, 0, frame.answer.segment());
            return frame.answer.length();
        } catch (Throwable t) {
            frame.thrown = t;
            return 0;
        }
    }

    private static RuntimeException rethrow(Throwable t) {
        if (t instanceof Error e) {
            throw e;
        }
        return t instanceof RuntimeException r ? r : new IllegalStateException(t);
    }
}
