package com.openmason.engine.rendering.debug;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.model.draw.ModelRenderer;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.joml.Matrix4fc;
import org.joml.Vector3dc;
import org.joml.Vector3fc;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * Lines, boxes, spheres, frusta and wire models drawn over a scene to see what a program is doing: the FFM binding of
 * {@code mason/debug_draw.h} ({@code mdd_*}, OpenMason #188), for a game and the editor's viewports alike.
 *
 * <p>Add shapes (world space, in double), {@link #draw} them in every view that shows them, {@link #advance} once a
 * frame. All lines go up in one upload and one draw call, whatever their {@link DebugStyle}s; wire models are queued by
 * {@link ModelRenderer#wireframe} and take their own.
 *
 * <p>Shapes may be added from any thread; the rest is for the GL thread. A buffer that is full takes nothing more (logged
 * once).
 */
public final class DebugDraw implements AutoCloseable {

    /** Must equal {@code MDD_ABI_VERSION} in debug_draw.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    private static final Logger logger = LoggerFactory.getLogger(DebugDraw.class);

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final NativeApi API = NativeApi.open("Mason debug draw", "mdd_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mdd_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle CREATE = API.function("mdd_buffer_create", FunctionDescriptor.of(ADDR));
    private static final MethodHandle DESTROY = API.function("mdd_buffer_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle LINES = status("mdd_lines", ADDR, ADDR, I32, ADDR);
    private static final MethodHandle PATH = status("mdd_path", ADDR, ADDR, I32, I32, ADDR);
    private static final MethodHandle POINTS = status("mdd_points", ADDR, ADDR, I32, ADDR);
    private static final MethodHandle BOX = status("mdd_box", ADDR, ADDR, ADDR, ADDR);
    private static final MethodHandle CIRCLE = status("mdd_circle", ADDR, ADDR, ADDR, F64, ADDR);
    private static final MethodHandle SPHERE = status("mdd_sphere", ADDR, ADDR, F64, ADDR);
    private static final MethodHandle FRUSTUM = status("mdd_frustum", ADDR, ADDR, ADDR, ADDR);
    private static final MethodHandle MODEL = status("mdd_model", ADDR, ADDR, ADDR, ADDR);
    private static final MethodHandle ADVANCE = status("mdd_advance", ADDR, F32);
    private static final MethodHandle CLEAR = status("mdd_clear", ADDR);
    private static final MethodHandle COUNT = status("mdd_count", ADDR, ADDR, ADDR);
    private static final MethodHandle PASS_CREATE = API.function("mdd_pass_create", FunctionDescriptor.of(ADDR, ADDR, ADDR));
    private static final MethodHandle PASS_DESTROY = API.function("mdd_pass_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle DRAW = status("mdd_draw", ADDR, ADDR, ADDR, ADDR);

    private static final int FULL = -2;
    private static final int THROUGH = 1;

    private final Arena arena = Arena.ofShared();
    private final MemorySegment style = arena.allocate(32, 4);
    /** Two points and a direction or a matrix. */
    private final MemorySegment shape = arena.allocate(48 + 64, 8);
    private final MemorySegment view = arena.allocate(152, 8);
    private Arena pointsArena = Arena.ofShared();
    private MemorySegment points = pointsArena.allocate(F64, 3 * 64);
    private MemorySegment buffer;
    private MemorySegment pass;
    private boolean fullLogged;

    public DebugDraw() {
        API.require();
        try {
            buffer = (MemorySegment) CREATE.invokeExact();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (buffer.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
    }

    // ---- shapes ----

    /** Lines between pairs of points: 6 numbers each. */
    public synchronized void lines(double[] ends, DebugStyle style) {
        add(() -> (int) LINES.invokeExact(live(), list(ends), ends.length / 6, styled(style)));
    }

    public synchronized void line(double ax, double ay, double az, double bx, double by, double bz, DebugStyle style) {
        put(0, ax, ay, az);
        put(24, bx, by, bz);
        add(() -> (int) LINES.invokeExact(live(), shape, 1, styled(style)));
    }

    /** From each point (3 numbers) to the next, and if {@code closed} from the last to the first. */
    public synchronized void path(double[] xyz, boolean closed, DebugStyle style) {
        add(() -> (int) PATH.invokeExact(live(), list(xyz), xyz.length / 3, closed ? 1 : 0, styled(style)));
    }

    /** A square of the style's width. */
    public synchronized void point(double x, double y, double z, DebugStyle style) {
        put(0, x, y, z);
        add(() -> (int) POINTS.invokeExact(live(), shape, 1, styled(style)));
    }

    /** The edges of an axis-aligned box. */
    public synchronized void box(double minX, double minY, double minZ, double maxX, double maxY, double maxZ,
                                 DebugStyle style) {
        put(0, minX, minY, minZ);
        put(24, maxX, maxY, maxZ);
        add(() -> (int) BOX.invokeExact(live(), shape, shape.asSlice(24), styled(style)));
    }

    /** A circle around {@code normal}. */
    public synchronized void circle(double x, double y, double z, Vector3fc normal, double radius, DebugStyle style) {
        put(0, x, y, z);
        for (int a = 0; a < 3; a++) shape.set(F32, 48 + a * 4L, normal.get(a));
        add(() -> (int) CIRCLE.invokeExact(live(), shape, shape.asSlice(48), radius, styled(style)));
    }

    /** A sphere's three great circles. */
    public synchronized void sphere(double x, double y, double z, double radius, DebugStyle style) {
        put(0, x, y, z);
        add(() -> (int) SPHERE.invokeExact(live(), shape, radius, styled(style)));
    }

    /** What a camera sees; {@code viewProjection} takes positions relative to {@code origin}. */
    public synchronized void frustum(Matrix4fc viewProjection, Vector3dc origin, DebugStyle style) {
        put(0, origin.x(), origin.y(), origin.z());
        put(shape, 48, viewProjection);
        add(() -> (int) FRUSTUM.invokeExact(live(), shape.asSlice(48), shape, styled(style)));
    }

    /** A posed model's edges, for this frame: {@link ModelRenderer#wireframe} describes it ({@code mmd_draw}). */
    public synchronized void model(MemorySegment draw, Vector3dc origin, DebugStyle style) {
        put(0, origin.x(), origin.y(), origin.z());
        add(() -> (int) MODEL.invokeExact(live(), draw, shape, styled(style)));
    }

    // ---- the frame ----

    /**
     * Draws everything into the bound framebuffer's viewport.
     *
     * @param origin what {@code view} takes positions relative to (a game's render origin; an editor's is zero)
     * @param models draws the wire models; null leaves them out
     * @return the draw calls
     */
    public synchronized int draw(Matrix4fc view, Matrix4fc projection, Vector3dc origin, ModelRenderer models) {
        put(this.view, 0, view);
        put(this.view, 64, projection);
        for (int a = 0; a < 3; a++) this.view.set(F64, 128 + a * 8L, origin.get(a));
        try {
            if (pass == null) pass = createPass();
            MemorySegment modelPass = models == null || models.pointer() == null ? MemorySegment.NULL : models.pointer();
            return check((int) DRAW.invokeExact(pass, live(), this.view, modelPass));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Ends a frame {@code seconds} long: what has been drawn and has had its time goes. */
    public synchronized void advance(float seconds) {
        try {
            check((int) ADVANCE.invokeExact(live(), seconds));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public synchronized void clear() {
        try {
            check((int) CLEAR.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The lines it holds. */
    public synchronized int lineCount() {
        try {
            check((int) COUNT.invokeExact(live(), shape, MemorySegment.NULL));
            return shape.get(I32, 0);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** On the GL thread, when it has drawn. */
    @Override
    public synchronized void close() {
        if (buffer == null) return;
        try {
            if (pass != null) PASS_DESTROY.invokeExact(pass);
            DESTROY.invokeExact(buffer);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            pass = null;
            buffer = null;
            pointsArena.close();
            arena.close();
        }
    }

    // ---- marshalling ----

    private static MemorySegment createPass() throws Throwable {
        CendaRender.requireGl();
        try (Arena once = Arena.ofConfined()) {
            MemorySegment made = (MemorySegment) PASS_CREATE.invokeExact(
                once.allocateFrom(ShaderResourceLoader.load("/shaders/debug/lines.vert")),
                once.allocateFrom(ShaderResourceLoader.load("/shaders/debug/lines.frag")));
            if (made.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
            return made;
        }
    }

    private interface Call {
        int run() throws Throwable;
    }

    private void add(Call call) {
        int result;
        try {
            result = call.run();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (result != FULL) {
            check(result);
        } else if (!fullLogged) {
            fullLogged = true;
            logger.warn("Debug draw takes no more shapes: {}", lastError());
        }
    }

    private MemorySegment live() {
        if (buffer == null) throw new IllegalStateException("the debug draw is closed");
        return buffer;
    }

    private MemorySegment styled(DebugStyle s) {
        style.set(F32, 0, s.r());
        style.set(F32, 4, s.g());
        style.set(F32, 8, s.b());
        style.set(F32, 12, s.a());
        style.set(F32, 16, s.width());
        style.set(F32, 20, s.seconds());
        style.set(I32, 24, s.through() ? THROUGH : 0);
        return style;
    }

    private void put(long offset, double x, double y, double z) {
        shape.set(F64, offset, x);
        shape.set(F64, offset + 8, y);
        shape.set(F64, offset + 16, z);
    }

    private MemorySegment list(double[] values) {
        if (values.length * 8L > points.byteSize()) {
            pointsArena.close();
            pointsArena = Arena.ofShared();
            points = pointsArena.allocate(F64, Math.max(values.length, points.byteSize() / 4));
        }
        MemorySegment.copy(values, 0, points, F64, 0, values.length);
        return points;
    }

    /** Column-major, as GL takes it. */
    private static void put(MemorySegment out, long offset, Matrix4fc m) {
        for (int c = 0; c < 4; c++) {
            for (int r = 0; r < 4; r++) out.set(F32, offset + (c * 4L + r) * 4, m.get(c, r));
        }
    }

    private static MethodHandle status(String name, MemoryLayout... parameters) {
        return API.function(name, FunctionDescriptor.of(I32, parameters));
    }

    private static int check(int result) {
        if (result >= 0) return result;
        if (result == -1) throw new IllegalArgumentException(lastError());
        throw new IllegalStateException(lastError());
    }

    private static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
