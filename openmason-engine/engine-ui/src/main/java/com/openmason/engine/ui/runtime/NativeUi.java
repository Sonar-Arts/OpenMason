package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.abi.UiAbi;
import com.openmason.engine.ui.data.NativeCalls;
import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.data.ValueCodec;
import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.theme.UiTheme;
import com.openmason.engine.ui.theme.UiThemes;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.Arrays;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.function.LongSupplier;

/**
 * The native UI runtime's binding ({@code mui_*}, mason/ui.h): imported documents, and one open one. Structured data
 * crosses as {@link UiValue}s in the encoding Lua values use. An open document: UI thread only.
 */
public final class NativeUi implements AutoCloseable {

    /** Answers what the runtime asks (mason/ui.h lists the questions): what {@link ValueCodec} takes, null for nothing. */
    @FunctionalInterface
    interface Host {
        Object ask(String question, UiValue about);
    }

    private static final int ERR_ARG = UiAbi.MUI_ERR_ARG;
    private static final int THEME_NAME = 1, ENGINE_WIDGET = 2; // mui_name_kind

    private static final Logger LOGGER = LoggerFactory.getLogger(NativeUi.class);
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;

    private static final Map<String, MemorySegment> OPERATIONS = new ConcurrentHashMap<>(); // names as C strings
    private static boolean logging;
    private static UiTheme registered; // whose widgets native code knows

    // ── the library ─────────────────────────────────────────────────────────

    /** @throws IllegalStateException when the native library is missing or of another build */
    public static void require() {
        if (!MasonPaint.isAvailable()) {
            throw new IllegalStateException("the native UI is unavailable: " + MasonPaint.unavailableReason());
        }
        UiAbi.API.require();
    }

    static boolean isThemeName(String name) {
        return name != null && (kind(name) & THEME_NAME) != 0;
    }

    static boolean isBuiltIn(String widget) {
        return widget != null && (kind(widget) & ENGINE_WIDGET) != 0;
    }

    private static int kind(String name) {
        require();
        try (Arena a = Arena.ofConfined()) {
            return UiAbi.mui_name_kind(a.allocateFrom(name));
        }
    }

    /** Before documents: where native code logs, and the widgets of the game's theme. */
    private static synchronized void prepareLibrary() {
        require();
        UiTheme theme = UiThemes.installed();
        try (Arena a = Arena.ofConfined()) {
            if (!logging) {
                logging = true;
                UiAbi.mui_set_log(UiAbi.mui_set_log_log.pointer(NativeUi::log, Arena.global()), MemorySegment.NULL);
            }
            if (registered != theme) {
                ValueCodec in = new ValueCodec(a).encode(Map.of("widgets",
                    theme.widgets().stream().map(w -> w.descriptor().wire(w.accessibleRole())).toList(), "aliases", theme.widgetAliases()));
                if (UiAbi.mui_set_widgets(in.segment(), in.length()) < 0) {
                    throw new IllegalArgumentException(lastError());
                }
                registered = theme;
            }
        }
    }

    private static void log(MemorySegment user, int level, MemorySegment line) {
        String s = line.reinterpret(Long.MAX_VALUE).getString(0);
        switch (level) {
            case 0 -> LOGGER.info(s);
            case 1 -> LOGGER.warn(s);
            default -> LOGGER.error(s);
        }
    }

    // ── imported documents ──────────────────────────────────────────────────

    /** What a call that may refuse a document answered. */
    record Outcome(MemorySegment address, UiValue report) {
    }

    /** @return without an address when the document is refused: then the report says why */
    static Outcome load(Map<String, Object> setup, UiContent.Opener read) {
        prepareLibrary();
        try (Arena a = Arena.ofConfined()) {
            ValueCodec in = new ValueCodec(a).encode(setup);
            MemorySegment report = a.allocate(ADDR);
            MemorySegment length = a.allocate(I64);
            MemorySegment made;
            NativeCalls.enter();
            try {
                made = UiAbi.mui_document_load(in.segment(), in.length(), asked(a, new Answers(reading(read), a)),
                    MemorySegment.NULL, report, length);
            } finally {
                NativeCalls.leave();
            }
            return outcome(made, ValueCodec.decode(report.get(ADDR, 0), length.get(I64, 0)));
        }
    }

    static UiValue check(MemorySegment document, Object offer, UiContent.Opener read) {
        try (Arena a = Arena.ofConfined()) {
            ValueCodec in = new ValueCodec(a).encode(offer);
            MemorySegment report = a.allocate(ADDR);
            long length;
            NativeCalls.enter();
            try {
                length = UiAbi.mui_document_check(document, in.segment(), in.length(),
                    asked(a, new Answers(reading(read), a)), MemorySegment.NULL, report);
            } finally {
                NativeCalls.leave();
            }
            return ValueCodec.decode(report.get(ADDR, 0), checked(length));
        }
    }

    static void release(MemorySegment document) {
        UiAbi.mui_document_release(document);
    }

    private static Outcome outcome(MemorySegment made, UiValue report) {
        if (made.equals(MemorySegment.NULL)) {
            if (report instanceof UiValue.Null) { // no fault of the document
                throw new IllegalStateException(lastError());
            }
            return new Outcome(null, report);
        }
        return new Outcome(made, report);
    }

    private static Host reading(UiContent.Opener opener) {
        return (question, about) -> question.equals("read") ? UiContent.read(opener, Wire.text(about)) : null;
    }

    // ── an open one ─────────────────────────────────────────────────────────

    private final Arena arena = Arena.ofShared();
    private final MemorySegment result = arena.allocate(ADDR);
    private final ValueCodec in = new ValueCodec(arena);
    private MemorySegment address;
    private boolean closeWanted;

    /** @throws UiActivationException when the document is refused */
    NativeUi(MemorySegment document, Map<String, Object> setup, Host host) {
        prepareLibrary();
        UiValue refused;
        try {
            MemorySegment callbacks = arena.allocate(MemoryLayout.structLayout(ADDR, ADDR));
            callbacks.setAtIndex(ADDR, 1, asked(arena, new Answers(host, arena)));
            MemorySegment length = arena.allocate(I64);
            in.encode(setup);
            Outcome made;
            NativeCalls.enter();
            try {
                made = outcome(UiAbi.mui_open_document(document, in.segment(), in.length(), callbacks, result,
                    length), ValueCodec.decode(result.get(ADDR, 0), length.get(I64, 0)));
            } finally {
                NativeCalls.leave();
            }
            address = made.address();
            refused = made.report();
        } catch (Throwable t) {
            arena.close();
            throw t;
        }
        if (address == null) {
            arena.close();
            throw UiActivationException.of(refused);
        }
    }

    private long down(LongSupplier call) {
        if (address == null) {
            throw new IllegalStateException("the document is closed");
        }
        long rc;
        NativeCalls.enter();
        try {
            rc = checked(call.getAsLong());
        } finally {
            NativeCalls.leave();
        }
        return rc;
    }

    private static long checked(long rc) {
        if (rc == ERR_ARG) {
            throw new IllegalArgumentException(lastError());
        }
        if (rc < 0) {
            throw new IllegalStateException(lastError());
        }
        return rc;
    }

    /** Time passes: input timers, then animations and scripts. Before {@link #layout}, once per host frame. */
    void frame(double seconds) {
        down(() -> UiAbi.mui_frame(address, seconds));
    }

    void layout(UiMetrics m) {
        down(() -> UiAbi.mui_layout(address, m.viewportWidth(), m.viewportHeight(), m.uiScale(), m.pixelRatio()));
    }

    /** Draw providers do their GL work, before the frame's surface is begun. */
    void prepare() {
        down(() -> UiAbi.mui_prepare(address));
    }

    void paint(Canvas canvas, float tooltipScale) {
        down(() -> UiAbi.mui_paint(address, canvas.surfaceAddress(), tooltipScale));
    }

    /** Operation {@code op} (native/paint/src/ui_abi.cpp) with positional arguments. */
    UiValue call(String op, UiValue... args) {
        MemorySegment name = OPERATIONS.computeIfAbsent(op, o -> Arena.global().allocateFrom(o));
        in.encode(args.length == 0 ? null : Arrays.asList(args));
        return answered(() -> UiAbi.mui_call(address, name, in.segment(), in.length(), result));
    }

    /** @return what refuses it, null when the document took the place of the open one */
    UiValue replace(MemorySegment document, Object offer) {
        in.encode(offer);
        UiValue refused = answered(() ->
            UiAbi.mui_replace_document(address, document, in.segment(), in.length(), result));
        return refused instanceof UiValue.Null ? null : refused;
    }

    /** The answer is read before a close that waited for this call may free it. */
    private UiValue answered(LongSupplier call) {
        NativeCalls.enter();
        try {
            long length = down(call);
            return ValueCodec.decode(length == 0 ? MemorySegment.NULL : result.get(ADDR, 0), length);
        } finally {
            NativeCalls.leave();
        }
    }

    boolean isClosed() {
        return address == null || closeWanted;
    }

    /** A document may close itself from a handler: then it goes when the outermost native call returns. */
    @Override
    public void close() {
        if (!isClosed()) {
            closeWanted = true;
            NativeCalls.whenOut(this::free);
        }
    }

    private void free() {
        try {
            UiAbi.mui_close(address);
        } finally {
            address = null;
            arena.close();
        }
    }

    // ── questions ───────────────────────────────────────────────────────────

    /** One host's side of the {@code ask} callback; its answer stays until the next question. */
    private static final class Answers {
        private final Host host;
        private final ValueCodec answer;

        Answers(Host host, Arena arena) {
            this.host = host;
            answer = new ValueCodec(arena);
        }

        /** Nothing may throw through native code. */
        long ask(MemorySegment user, MemorySegment question, MemorySegment about, long length, MemorySegment out) {
            String q = question.reinterpret(Long.MAX_VALUE).getString(0);
            try {
                Object v = host.ask(q, ValueCodec.decode(about, length));
                if (v == null || v instanceof UiValue.Null) {
                    return 0;
                }
                answer.encode(v);
                out.reinterpret(ADDR.byteSize()).set(ADDR, 0, answer.segment());
                return answer.length();
            } catch (RuntimeException e) {
                LOGGER.error("UI host question '{}' failed", q, e);
            } catch (Error e) {
                NativeCalls.failed(e);
            }
            return 0;
        }
    }

    private static MemorySegment asked(Arena arena, Answers answers) {
        return UiAbi.mui_ask.pointer(answers::ask, arena);
    }

    private static String lastError() {
        return UiAbi.mui_last_error().reinterpret(Long.MAX_VALUE).getString(0);
    }
}
