package com.openmason.engine.ui.runtime;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiStyleSheet;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.UiVocabulary;
import com.openmason.engine.format.omui.io.AnimationCodec;
import com.openmason.engine.format.omui.io.DocumentCodec;
import com.openmason.engine.format.omui.io.StateMachineCodec;
import com.openmason.engine.format.omui.io.StyleCodec;
import com.openmason.engine.ui.cenda.LuaValueReader;
import com.openmason.engine.ui.cenda.LuaValueWriter;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.runtime.widget.PropertyDescriptor;
import com.openmason.engine.ui.runtime.widget.WidgetDescriptor;
import com.openmason.engine.ui.theme.UiThemeWidget;
import com.openmason.engine.ui.theme.UiThemes;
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
import java.lang.invoke.MethodType;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.function.Function;

/**
 * The native UI runtime's binding ({@code mui_*}, mason/ui.h, OpenMason #5): one document instance. Structured data
 * crosses as {@link UiValue}s in the encoding Lua values use. UI thread only.
 */
public final class NativeUi implements AutoCloseable {

    /** Must equal {@code MUI_ABI_VERSION}. */
    private static final int EXPECTED_ABI = 2;

    // MUI_OP_*
    public static final int DUMP = 1;
    public static final int DIAGNOSTICS = 2;
    public static final int HIT = 3;
    public static final int WRITE = 4;
    public static final int STATE = 5;
    public static final int SCROLL = 6;
    public static final int POINTER = 7;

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
    private static final MethodHandle CALL = MasonPaint.function("mui_call", I64, ADDR, I32, ADDR, I64, ADDR);

    /** Finds the element a measure call is about by its key. */
    private final Function<String, UiElement> elements;
    private final UiRuntimeContext context;
    private final Arena arena = Arena.ofShared();
    private final MemorySegment result = arena.allocate(ADDR);
    private final LuaValueWriter in = new LuaValueWriter(arena, 1 << 12);
    private final LuaValueWriter answer = new LuaValueWriter(arena, 1 << 12);
    private final float[] size = new float[2];
    private MemorySegment address;

    /** @param elements the Java elements whose content {@code context}'s measurer reads */
    public NativeUi(OmuiArchive document, UiRuntimeContext context, Function<String, UiElement> elements) {
        this.context = context;
        this.elements = elements;
        try {
            int abi = (int) ABI.invokeExact();
            if (abi != EXPECTED_ABI) {
                throw new IllegalStateException("native UI ABI " + abi + ", expected " + EXPECTED_ABI + "; rebuild it");
            }
            MemorySegment host = arena.allocate(MemoryLayout.structLayout(ADDR, ADDR, ADDR, ADDR));
            host.setAtIndex(ADDR, 1, upcall("ask", FunctionDescriptor.of(I64, ADDR, I32, ADDR, I64, ADDR)));
            host.setAtIndex(ADDR, 2, upcall("measure",
                FunctionDescriptor.ofVoid(ADDR, ADDR, F32, I32, F32, I32, F32, ADDR)));
            host.setAtIndex(ADDR, 3, upcall("baseline", FunctionDescriptor.of(F32, ADDR, ADDR, F32, F32, F32)));
            Map<String, UiValue> setup = new LinkedHashMap<>();
            setup.put("document", document(document));
            setup.put("widgets", widgets(context));
            setup.put("theme", new UiValue.Arr(context.theme().stream().map(s -> (UiValue) StyleCodec.write(s)).toList()));
            setup.put("pixelGrid", UiValue.of(context.pixelGrid()));
            in.reset().value(new UiValue.Obj(setup));
            address = (MemorySegment) OPEN.invokeExact(in.segment(), (long) in.length(), host);
        } catch (Throwable t) {
            arena.close();
            throw rethrow(t);
        }
        if (address.equals(MemorySegment.NULL)) {
            arena.close();
            throw new IllegalArgumentException(lastError());
        }
    }

    // ── calls ───────────────────────────────────────────────────────────────

    /** Time passes: input timers, then animations. Before {@link #layout}, once per host frame. */
    public void frame(double seconds) {
        try {
            check((int) FRAME.invokeExact(address, seconds));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    public void layout(UiMetrics m) {
        try {
            check((int) LAYOUT.invokeExact(address, m.viewportWidth(), m.viewportHeight(), m.uiScale(), m.pixelRatio()));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Operation {@code op} with positional arguments. */
    public UiValue call(int op, UiValue... args) {
        in.reset().value(args.length == 0 ? UiValue.NULL : new UiValue.Arr(Arrays.asList(args)));
        try {
            long length = check((long) CALL.invokeExact(address, op, in.segment(), (long) in.length(), result));
            return LuaValueReader.decode(result.get(ADDR, 0), length);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    @Override
    public void close() {
        if (address == null) {
            return;
        }
        try {
            CLOSE.invokeExact(address);
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            address = null;
            arena.close();
        }
    }

    // ── what the runtime asks for; nothing may throw through native code ────

    private MemorySegment upcall(String method, FunctionDescriptor fd) throws ReflectiveOperationException {
        MethodType type = fd.toMethodType();
        return Linker.nativeLinker().upcallStub(MethodHandles.lookup().bind(this, method, type), fd, arena);
    }

    private long ask(MemorySegment user, int op, MemorySegment question, long length, MemorySegment out) {
        try {
            String id = ((UiValue.Str) LuaValueReader.decode(question, length)).value();
            UiValue v = switch (op) {
                case 1 -> document(context.source().component(id));
                case 2 -> {
                    UiStyleSheet sheet = context.source().styleSheet(id);
                    yield sheet == null ? null : StyleCodec.write(sheet);
                }
                case 3 -> {
                    double[] pivot = context.source().spritePivot(id);
                    yield pivot == null ? null : new UiValue.Arr(List.of(UiValue.of(pivot[0]), UiValue.of(pivot[1])));
                }
                default -> null;
            };
            if (v == null) {
                return 0;
            }
            answer.reset().value(v);
            out.reinterpret(ADDR.byteSize()).set(ADDR, 0, answer.segment());
            return answer.length();
        } catch (RuntimeException e) {
            LOGGER.error("UI host question {} failed", op, e);
            return 0;
        }
    }

    private void measure(MemorySegment user, MemorySegment key, float w, int wMode, float h, int hMode, float scale,
                         MemorySegment out) {
        size[0] = 0;
        size[1] = 0;
        try {
            context.measurer().measure(element(key), w, wMode, h, hMode, scale, size);
        } catch (RuntimeException e) {
            LOGGER.error("measuring failed", e);
        }
        MemorySegment.copy(size, 0, out.reinterpret(8), F32, 0, 2);
    }

    private float baseline(MemorySegment user, MemorySegment key, float w, float h, float scale) {
        try {
            return context.measurer().baseline(element(key), w, h, scale);
        } catch (RuntimeException e) {
            LOGGER.error("measuring a baseline failed", e);
            return h;
        }
    }

    private UiElement element(MemorySegment key) {
        return elements.apply(key.reinterpret(Long.MAX_VALUE).getString(0));
    }

    // ── values ──────────────────────────────────────────────────────────────

    private static UiValue document(OmuiArchive a) {
        if (a == null) {
            return null;
        }
        return new UiValue.Obj(Map.of("id", UiValue.of(a.manifest().documentId()), "kind",
            UiValue.of(a.manifest().kind().wire()), "document", DocumentCodec.write(a.document()), "styles",
            written(a.styles(), StyleCodec::write), "animations", written(a.animations(), AnimationCodec::write),
            "stateMachines", written(a.stateMachines(), StateMachineCodec::write)));
    }

    private static <T> UiValue written(Map<String, T> parts, Function<T, UiValue.Obj> codec) {
        Map<String, UiValue> out = new LinkedHashMap<>();
        parts.forEach((id, part) -> out.put(id, codec.apply(part)));
        return new UiValue.Obj(out);
    }

    private static UiValue widgets(UiRuntimeContext context) {
        List<UiValue> out = new ArrayList<>();
        for (WidgetDescriptor d : context.widgets().all()) {
            List<UiValue> properties = new ArrayList<>();
            for (PropertyDescriptor p : d.properties().values()) {
                properties.add(new UiValue.Obj(Map.of("name", UiValue.of(p.name()), "type", UiValue.of(p.type().wire()),
                    "default", p.defaultValue(), "keywords",
                    new UiValue.Arr(p.keywords().stream().map(k -> (UiValue) UiValue.of(k)).toList()))));
            }
            out.add(new UiValue.Obj(Map.of("type", UiValue.of(d.type()), "version", UiValue.of(d.version()),
                "acceptsChildren", UiValue.of(d.acceptsChildren()), "measured", UiValue.of(d.measured()), "properties",
                new UiValue.Arr(properties), "role", UiValue.of(role(d.type())))));
        }
        Map<String, UiValue> aliases = new LinkedHashMap<>();
        UiVocabulary.widgetAliases().forEach((bare, type) -> aliases.put(bare, UiValue.of(type)));
        return new UiValue.Obj(Map.of("widgets", new UiValue.Arr(out), "aliases", new UiValue.Obj(aliases)));
    }

    /** What a game's own widget is to assistive technology; the built-in types' roles are native. */
    private static String role(String type) {
        UiThemeWidget w = UiThemes.installed().widget(type);
        return w == null ? "none" : w.accessibleRole();
    }

    private static long check(long rc) {
        if (rc < 0) {
            throw new IllegalArgumentException(lastError());
        }
        return rc;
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
