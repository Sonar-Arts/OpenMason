package com.openmason.engine.rendering.debug;

import com.openmason.engine.abi.DebugDrawAbi;
import com.openmason.engine.abi.DebugDrawAbi.mdd_style;
import com.openmason.engine.abi.DebugDrawAbi.mdd_view;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.model.draw.ModelRenderer;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.joml.Matrix4fc;
import org.joml.Vector3dc;
import org.joml.Vector3fc;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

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

    private static final Logger logger = LoggerFactory.getLogger(DebugDraw.class);

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;

    private static final NativeApi API = DebugDrawAbi.API;

    private static final int FULL = -2;
    private static final int THROUGH = 1;

    private final Arena arena = Arena.ofShared();
    private final MemorySegment style = mdd_style.allocate(arena);
    /** Two points and a direction or a matrix. */
    private final MemorySegment shape = arena.allocate(48 + 64, 8);
    private final MemorySegment view = mdd_view.allocate(arena);
    private Arena pointsArena = Arena.ofShared();
    private MemorySegment points = pointsArena.allocate(F64, 3 * 64);
    private MemorySegment buffer;
    private MemorySegment pass;
    private boolean fullLogged;

    public DebugDraw() {
        API.require();
        buffer = DebugDrawAbi.mdd_buffer_create();
        if (buffer.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
    }

    // ---- shapes ----

    /** Lines between pairs of points: 6 numbers each. */
    public synchronized void lines(double[] ends, DebugStyle style) {
        add(() -> DebugDrawAbi.mdd_lines(live(), list(ends), ends.length / 6, styled(style)));
    }

    public synchronized void line(double ax, double ay, double az, double bx, double by, double bz, DebugStyle style) {
        put(0, ax, ay, az);
        put(24, bx, by, bz);
        add(() -> DebugDrawAbi.mdd_lines(live(), shape, 1, styled(style)));
    }

    /** From each point (3 numbers) to the next, and if {@code closed} from the last to the first. */
    public synchronized void path(double[] xyz, boolean closed, DebugStyle style) {
        add(() -> DebugDrawAbi.mdd_path(live(), list(xyz), xyz.length / 3, closed ? 1 : 0, styled(style)));
    }

    /** A square of the style's width. */
    public synchronized void point(double x, double y, double z, DebugStyle style) {
        put(0, x, y, z);
        add(() -> DebugDrawAbi.mdd_points(live(), shape, 1, styled(style)));
    }

    /** The edges of an axis-aligned box. */
    public synchronized void box(double minX, double minY, double minZ, double maxX, double maxY, double maxZ,
                                 DebugStyle style) {
        put(0, minX, minY, minZ);
        put(24, maxX, maxY, maxZ);
        add(() -> DebugDrawAbi.mdd_box(live(), shape, shape.asSlice(24), styled(style)));
    }

    /** A circle around {@code normal}. */
    public synchronized void circle(double x, double y, double z, Vector3fc normal, double radius, DebugStyle style) {
        put(0, x, y, z);
        for (int a = 0; a < 3; a++) shape.set(F32, 48 + a * 4L, normal.get(a));
        add(() -> DebugDrawAbi.mdd_circle(live(), shape, shape.asSlice(48), radius, styled(style)));
    }

    /** A sphere's three great circles. */
    public synchronized void sphere(double x, double y, double z, double radius, DebugStyle style) {
        put(0, x, y, z);
        add(() -> DebugDrawAbi.mdd_sphere(live(), shape, radius, styled(style)));
    }

    /** What a camera sees; {@code viewProjection} takes positions relative to {@code origin}. */
    public synchronized void frustum(Matrix4fc viewProjection, Vector3dc origin, DebugStyle style) {
        put(0, origin.x(), origin.y(), origin.z());
        put(shape, 48, viewProjection);
        add(() -> DebugDrawAbi.mdd_frustum(live(), shape.asSlice(48), shape, styled(style)));
    }

    /** A posed model's edges, for this frame: {@link ModelRenderer#wireframe} describes it ({@code mmd_draw}). */
    public synchronized void model(MemorySegment draw, Vector3dc origin, DebugStyle style) {
        put(0, origin.x(), origin.y(), origin.z());
        add(() -> DebugDrawAbi.mdd_model(live(), draw, shape, styled(style)));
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
        put(this.view, mdd_view.view, view);
        put(this.view, mdd_view.projection, projection);
        for (int a = 0; a < 3; a++) mdd_view.set_origin(this.view, a, origin.get(a));
        if (pass == null) pass = createPass();
        MemorySegment modelPass = models == null || models.pointer() == null ? MemorySegment.NULL : models.pointer();
        return check(DebugDrawAbi.mdd_draw(pass, live(), this.view, modelPass));
    }

    /** Ends a frame {@code seconds} long: what has been drawn and has had its time goes. */
    public synchronized void advance(float seconds) {
        check(DebugDrawAbi.mdd_advance(live(), seconds));
    }

    public synchronized void clear() {
        check(DebugDrawAbi.mdd_clear(live()));
    }

    /** The lines it holds. */
    public synchronized int lineCount() {
        check(DebugDrawAbi.mdd_count(live(), shape, MemorySegment.NULL));
        return shape.get(I32, 0);
    }

    /** On the GL thread, when it has drawn. */
    @Override
    public synchronized void close() {
        if (buffer == null) return;
        try {
            if (pass != null) DebugDrawAbi.mdd_pass_destroy(pass);
            DebugDrawAbi.mdd_buffer_destroy(buffer);
        } finally {
            pass = null;
            buffer = null;
            pointsArena.close();
            arena.close();
        }
    }

    // ---- marshalling ----

    private static MemorySegment createPass() {
        CendaRender.requireGl();
        try (Arena once = Arena.ofConfined()) {
            MemorySegment made = DebugDrawAbi.mdd_pass_create(
                once.allocateFrom(ShaderResourceLoader.load("/shaders/debug/lines.vert")),
                once.allocateFrom(ShaderResourceLoader.load("/shaders/debug/lines.frag")));
            if (made.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
            return made;
        }
    }

    private interface Call {
        int run();
    }

    private void add(Call call) {
        int result;
        result = call.run();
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
        mdd_style.set_color(style, 0, s.r());
        mdd_style.set_color(style, 1, s.g());
        mdd_style.set_color(style, 2, s.b());
        mdd_style.set_color(style, 3, s.a());
        mdd_style.set_width(style, s.width());
        mdd_style.set_seconds(style, s.seconds());
        mdd_style.set_flags(style, s.through() ? THROUGH : 0);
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

    private static int check(int result) {
        if (result >= 0) return result;
        if (result == -1) throw new IllegalArgumentException(lastError());
        throw new IllegalStateException(lastError());
    }

    private static String lastError() {
        return NativeApi.text(DebugDrawAbi.mdd_last_error());
    }
}
