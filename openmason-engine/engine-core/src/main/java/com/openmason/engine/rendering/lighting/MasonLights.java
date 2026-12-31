package com.openmason.engine.rendering.lighting;

import com.openmason.engine.abi.LightsAbi;
import com.openmason.engine.abi.LightsAbi.mlt_candidate;
import com.openmason.engine.abi.LightsAbi.mlt_cascade;
import com.openmason.engine.abi.LightsAbi.mlt_light;
import com.openmason.engine.abi.LightsAbi.mlt_lights_frame;
import com.openmason.engine.abi.LightsAbi.mlt_pshadow_caster;
import com.openmason.engine.abi.LightsAbi.mlt_pshadow_cube;
import com.openmason.engine.abi.LightsAbi.mlt_pshadow_settings;
import com.openmason.engine.abi.LightsAbi.mlt_pshadow_view;
import com.openmason.engine.abi.LightsAbi.mlt_published;
import com.openmason.engine.abi.LightsAbi.mlt_select_settings;
import com.openmason.engine.abi.LightsAbi.mlt_selection;
import com.openmason.engine.abi.LightsAbi.mlt_sun_cover;
import com.openmason.engine.abi.LightsAbi.mlt_sun_frame;
import com.openmason.engine.abi.LightsAbi.mlt_sun_plan;
import com.openmason.engine.abi.LightsAbi.mlt_sun_settings;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.shadow.ShadowCascade;
import com.openmason.engine.rendering.shadow.ShadowSettings;
import org.joml.Matrix4fc;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.Objects;

/**
 * FFM binding for the engine's native dynamic lights ({@code mason/lights.h}, {@code mlt_*}, OpenMason #131): light
 * selection and the shared {@code MasonLights} uniform block ({@link Selector}, {@link Block}), cached point-light
 * shadows ({@link PointShadows}), the sun cascade schedule ({@link SunSchedule}) and the per-light bounce volumes
 * ({@link Indirect}). Every rule lives in the native library; this class resolves the symbols, checks the
 * handshake, marshals structs and owns the native objects' lifetime.
 *
 * <p>No Java fallback: when the library is missing or its ABI differs, every call throws
 * {@link IllegalStateException} with {@link #unavailableReason()}. A refused value ({@code MLT_ERR_ARG}) is an
 * {@link IllegalArgumentException} carrying {@code mlt_last_error}; any other failure an
 * {@link IllegalStateException}.
 *
 * <p>Threading: every object here owns a confined arena, so it belongs to the thread that created it (the header's
 * rule: an object belongs to one thread, the render thread). The per-frame calls reuse preallocated native
 * segments; the candidate, light, cube and caster lists grow by doubling and are otherwise reused.
 */
public final class MasonLights {

    /** {@code MLT_OK} and the {@code MLT_ERR_*} codes. */
    static final int OK = LightsAbi.MLT_OK, ERR_ARG = LightsAbi.MLT_ERR_ARG, ERR_STATE = LightsAbi.MLT_ERR_STATE,
        ERR_GL = LightsAbi.MLT_ERR_GL, ERR_ALLOC = LightsAbi.MLT_ERR_ALLOC;

    /** {@code MLT_MAX_NEAR}: near (shadowed, bounce-lit) light slots. */
    public static final int MAX_NEAR = LightsAbi.MLT_MAX_NEAR;
    /** {@code MLT_MAX_FAR}: far (unshadowed) light slots. */
    public static final int MAX_FAR = LightsAbi.MLT_MAX_FAR;
    /** {@code MLT_FAR_GRID_X/Y/Z}: the far lights' lookup grid, in cells. */
    public static final int FAR_GRID_X = LightsAbi.MLT_FAR_GRID_X, FAR_GRID_Y = LightsAbi.MLT_FAR_GRID_Y,
        FAR_GRID_Z = LightsAbi.MLT_FAR_GRID_Z;
    /** {@code MLT_FAR_GRID_CELLS}. */
    public static final int FAR_GRID_CELLS = FAR_GRID_X * FAR_GRID_Y * FAR_GRID_Z;
    /** {@code MLT_SHADOW_FACES}: depth views per point light. */
    public static final int SHADOW_FACES = LightsAbi.MLT_SHADOW_FACES;
    /** {@code MLT_INDIRECT_SIZE}: cells per bounce-volume edge; the light sits in cell 11. */
    public static final int INDIRECT_SIZE = LightsAbi.MLT_INDIRECT_SIZE;
    /** {@code MLT_INDIRECT_GRID}: volumes tiled GRID x GRID in the atlas. */
    public static final int INDIRECT_GRID = LightsAbi.MLT_INDIRECT_GRID;
    /** Cells of one bounce volume (INDIRECT_SIZE cubed). */
    public static final int INDIRECT_CELLS = INDIRECT_SIZE * INDIRECT_SIZE * INDIRECT_SIZE;
    /** {@code MLT_MAX_CASCADES}: sun cascades the schedule handles. */
    public static final int MAX_CASCADES = LightsAbi.MLT_MAX_CASCADES;
    /** {@code MLT_BLOCK_VEC4S}: vec4 rows of the std140 {@code MasonLights} block. */
    public static final int BLOCK_VEC4S = 2 + 2 * MAX_NEAR + 2 * MAX_FAR
        + (FAR_GRID_CELLS + MAX_FAR) / 4;
    /** {@code MLT_BLOCK_FLOATS}. */
    public static final int BLOCK_FLOATS = BLOCK_VEC4S * 4;
    /**
     * The engine's uniform-buffer binding point for the {@code MasonLights} block (0 is the atmosphere's fog block).
     */
    public static final int BINDING = 1;
    /** The engine's texture unit for the point-shadow depth array ({@code u_pointShadowMap}). */
    public static final int POINT_SHADOW_UNIT = 6;
    /** The engine's texture unit for the bounce atlas ({@code u_pointIndirectMap}). */
    public static final int INDIRECT_UNIT = 8;
    /** {@code MLT_CANDIDATE_LOCAL}: a carried light, only lit within the local reach (dropped beyond it). */
    public static final int CANDIDATE_LOCAL = LightsAbi.MLT_CANDIDATE_LOCAL;
    /** {@code MLT_CELL_OPEN}: light passes. */
    public static final byte CELL_OPEN = 0;
    /** {@code MLT_CELL_SOLID}: blocks light and reflects it. */
    public static final byte CELL_SOLID = 1;
    /** {@code MLT_CELL_UNKNOWN}: blocks light, reflects none (unloaded space). */
    public static final byte CELL_UNKNOWN = 2;
    /** {@code MLT_INDIRECT_REFLECTANCE}, {@code MLT_INDIRECT_STEP_TRANSMISSION}, {@code MLT_INDIRECT_SPREAD_STEPS}. */
    public static final float INDIRECT_REFLECTANCE = LightsAbi.MLT_INDIRECT_REFLECTANCE,
        INDIRECT_STEP_TRANSMISSION = LightsAbi.MLT_INDIRECT_STEP_TRANSMISSION;
    public static final int INDIRECT_SPREAD_STEPS = LightsAbi.MLT_INDIRECT_SPREAD_STEPS;

    /** Selection entries one {@link Selector#select} can write (near_limit + far_capacity never exceeds this). */
    private static final int SELECTION_CAPACITY = MAX_NEAR + MAX_FAR;

    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    private static final ValueLayout.OfByte U8 = ValueLayout.JAVA_BYTE;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE = LightsAbi.API.failure();

    private static volatile boolean glLoaded;

    private MasonLights() {
    }

    /** True when the native lights loaded and passed their handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native lights are unavailable, or null when they are available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static void requireAvailable() {
        if (!isAvailable()) throw new IllegalStateException(FAILURE);
    }

    /** {@code mlt_abi_version} of the loaded library. */
    static int abiVersion() {
        requireAvailable();
        return LightsAbi.mlt_abi_version();
    }

    /** Loads the GL table into the library once (cx_gl_load through {@link CendaRender}); a context must be current. */
    private static void ensureGl() {
        if (glLoaded) return;
        CendaRender.requireGl();
        glLoaded = true;
    }

    private static String lastError() {
        try {
            MemorySegment text = LightsAbi.mlt_last_error();
            return text.equals(MemorySegment.NULL) ? "unknown error" : text.reinterpret(4096).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    private static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }

    /**
     * A non-negative result passes through (MLT_OK or a documented value); MLT_ERR_ARG is the caller's
     * {@link IllegalArgumentException}; anything else an {@link IllegalStateException}.
     */
    private static int check(int result, String call) {
        if (result >= 0) return result;
        if (result == ERR_ARG) throw new IllegalArgumentException(call + ": " + lastError());
        throw new IllegalStateException(call + " failed (" + result + "): " + lastError());
    }

    private static MemorySegment created(MemorySegment ptr, String call) {
        if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException(call + ": " + lastError());
        return ptr;
    }

    // =============================================================================================
    // 1. Selection and the light block
    // =============================================================================================

    /** The flicker every light shares ({@code mlt_light_pulse}): 0 at the loop's ends, 1 at its middle. period > 0. */
    public static float pulse(float elapsed, float period) {
        requireAvailable();
        return LightsAbi.mlt_light_pulse(elapsed, period);
    }

    /** The intensity multiplier {@code floor + (1 - floor) * pulse} ({@code mlt_light_intensity}). */
    public static float intensity(float elapsed, float period, float floor) {
        requireAvailable();
        return LightsAbi.mlt_light_intensity(elapsed, period, floor);
    }

    /**
     * One bounce volume's radiance ({@code mlt_indirect_rebuild}), GL-free.
     *
     * @param size  cells per edge (>= 3)
     * @param cells {@code cells[(z * size + y) * size + x]}, {@link #CELL_OPEN} / {@link #CELL_SOLID} /
     *              {@link #CELL_UNKNOWN}
     * @param out   receives size^3 floats, x fastest
     */
    public static void rebuildIndirect(int size, byte[] cells, float sx, float sy, float sz, float radius, float[] out) {
        requireAvailable();
        long n = (long) size * size * size;
        if (size < 0 || cells.length < n || out.length < n) {
            throw new IllegalArgumentException("rebuildIndirect: cells and out need " + n + " entries");
        }
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment c = arena.allocate(Math.max(n, 1));
            MemorySegment.copy(cells, 0, c, U8, 0, (int) n);
            MemorySegment source = arena.allocateFrom(F32, sx, sy, sz);
            MemorySegment o = arena.allocate(F32, Math.max(n, 1));
            check(LightsAbi.mlt_indirect_rebuild(size, c, source, radius, o), "mlt_indirect_rebuild");
            MemorySegment.copy(o, F32, 0, out, 0, (int) n);
        }
    }

    /**
     * Packs the {@code MasonLights} block for a frame ({@code mlt_lights_pack}), GL-free: {@link #BLOCK_FLOATS}
     * floats (int fields as their int32 bits) into {@code out}, and each light's slot and pulse into the buffer's
     * {@link LightBuffer#slot} / {@link LightBuffer#pulse}.
     */
    public static void pack(LightBuffer lights, long originX, long originY, long originZ, float radius, float softCap,
                            float nightAmbient, float dayAmbient, boolean shadows, boolean indirect, float[] out) {
        requireAvailable();
        if (out.length < BLOCK_FLOATS) throw new IllegalArgumentException("pack: out needs " + BLOCK_FLOATS + " floats");
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment frame = arena.allocate(mlt_lights_frame.BYTES, mlt_lights_frame.ALIGN);
            writeFrame(frame, originX, originY, originZ, radius, softCap, nightAmbient, dayAmbient);
            MemorySegment block = arena.allocate(F32, BLOCK_FLOATS);
            check(LightsAbi.mlt_lights_pack(frame, lights.lights(), lights.count(), shadows ? 1 : 0, indirect ? 1 : 0,
                block, lights.published()), "mlt_lights_pack");
            MemorySegment.copy(block, F32, 0, out, 0, BLOCK_FLOATS);
        }
    }

    private static void writeFrame(MemorySegment frame, long ox, long oy, long oz, float radius, float softCap,
                                   float nightAmbient, float dayAmbient) {
        mlt_lights_frame.set_origin(frame, 0, ox);
        mlt_lights_frame.set_origin(frame, 1, oy);
        mlt_lights_frame.set_origin(frame, 2, oz);
        mlt_lights_frame.set_radius(frame, radius);
        mlt_lights_frame.set_soft_cap(frame, softCap);
        mlt_lights_frame.set_night_ambient(frame, nightAmbient);
        mlt_lights_frame.set_day_ambient(frame, dayAmbient);
    }

    /** {@code mlt_select_settings}: near slots (reserved included), far slots, and the local reach in blocks. */
    public record SelectSettings(int nearCapacity, int farCapacity, float localReach) {

        /** The engine's defaults ({@code mlt_select_settings_default}: 16 near, 64 far, reach 64). */
        public static SelectSettings defaults() {
            requireAvailable();
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment s = arena.allocate(mlt_select_settings.BYTES, mlt_select_settings.ALIGN);
                check(LightsAbi.mlt_select_settings_default(s), "mlt_select_settings_default");
                return new SelectSettings(mlt_select_settings.get_near_capacity(s), mlt_select_settings.get_far_capacity(s), mlt_select_settings.get_local_reach(s));
            }
        }

        void writeTo(MemorySegment s) {
            mlt_select_settings.set_near_capacity(s, nearCapacity);
            mlt_select_settings.set_far_capacity(s, farCapacity);
            mlt_select_settings.set_local_reach(s, localReach);
            mlt_select_settings.set_reserved(s, 0);
        }
    }

    /** A growable native array of fixed-size structs; growing moves it into a fresh confined arena. */
    private static final class NativeArray implements AutoCloseable {
        private final long stride;
        private Arena arena = Arena.ofConfined();
        private MemorySegment segment;
        private int capacity;

        NativeArray(long stride, int capacity) {
            this.stride = stride;
            this.capacity = capacity;
            this.segment = arena.allocate(stride * capacity, 8);
        }

        /** Makes room for {@code count} entries, keeping the first {@code keep}. */
        void ensure(int count, int keep) {
            if (count <= capacity) return;
            int grown = capacity;
            while (grown < count) grown = Math.multiplyExact(grown, 2);
            Arena next = Arena.ofConfined();
            MemorySegment bigger = next.allocate(stride * grown, 8);
            if (keep > 0) MemorySegment.copy(segment, 0, bigger, 0, stride * keep);
            arena.close();
            arena = next;
            segment = bigger;
            capacity = grown;
        }

        MemorySegment segment() {
            if (segment == null) throw new IllegalStateException("closed");
            return segment;
        }

        @Override
        public void close() {
            if (arena == null) return;
            arena.close();
            arena = null;
            segment = null;
        }
    }

    /**
     * The frame's candidate lights and their selection ({@code mlt_select}). {@link #clear}, {@link #add} each
     * candidate, then {@link #select}; the result is read with {@link #candidate}, {@link #near},
     * {@link #distanceSq}, nearest first. GL-free.
     */
    public static final class Selector implements AutoCloseable {

        private final Arena arena = Arena.ofConfined();
        private final NativeArray candidates = new NativeArray(mlt_candidate.BYTES, 64);
        private final MemorySegment selections = mlt_selection.allocate(arena, SELECTION_CAPACITY);
        private final MemorySegment settings = arena.allocate(mlt_select_settings.BYTES, mlt_select_settings.ALIGN);
        private final MemorySegment eye = arena.allocate(F64, 3);
        private final MemorySegment outCount = arena.allocate(I32);
        private int count;
        private int selected;

        private Selector() {
        }

        public static Selector create() {
            requireAvailable();
            return new Selector();
        }

        /** Forgets the candidates and the last selection. */
        public void clear() {
            count = 0;
            selected = 0;
        }

        /**
         * Adds a candidate ({@code mlt_candidate}): world position, tie order among equal distances (lower
         * {@code tieClass} first, then lower t0, t1, t2) and {@code MLT_CANDIDATE_*} flags.
         *
         * @return its index, which {@link #candidate} reports back
         */
        public int add(double x, double y, double z, int tieClass, long t0, long t1, long t2, int flags) {
            int i = count;
            candidates.ensure(i + 1, i);
            MemorySegment s = candidates.segment();
            long b = mlt_candidate.BYTES * i;
            mlt_candidate.set_position(s, b, 0, x);
            mlt_candidate.set_position(s, b, 1, y);
            mlt_candidate.set_position(s, b, 2, z);
            mlt_candidate.set_tie(s, b, 0, t0);
            mlt_candidate.set_tie(s, b, 1, t1);
            mlt_candidate.set_tie(s, b, 2, t2);
            mlt_candidate.set_tie_class(s, b, tieClass);
            mlt_candidate.set_flags(s, b, flags);
            count = i + 1;
            return i;
        }

        /** Candidates added since {@link #clear}. */
        public int count() {
            return count;
        }

        /**
         * Ranks the candidates against the eye and picks the frame's lights.
         *
         * @param reservedNear near slots the host fills itself before the selected ones
         * @return how many were selected
         */
        public int select(SelectSettings select, double eyeX, double eyeY, double eyeZ, int reservedNear) {
            select.writeTo(settings);
            eye.set(F64, 0, eyeX);
            eye.set(F64, 8, eyeY);
            eye.set(F64, 16, eyeZ);
            check(LightsAbi.mlt_select(settings, eye, reservedNear, candidates.segment(), count, selections,
                SELECTION_CAPACITY, outCount), "mlt_select");
            selected = outCount.get(I32, 0);
            return selected;
        }

        /** Entries of the last {@link #select}. */
        public int selected() {
            return selected;
        }

        /** The candidate index of selection entry {@code i}. */
        public int candidate(int i) {
            return mlt_selection.get_candidate(selections, mlt_selection.BYTES * Objects.checkIndex(i, selected));
        }

        /** Whether selection entry {@code i} is in the near tier. */
        public boolean near(int i) {
            return mlt_selection.get_near(selections, mlt_selection.BYTES * Objects.checkIndex(i, selected)) != 0;
        }

        /** The ranked squared distance of selection entry {@code i}. */
        public float distanceSq(int i) {
            return mlt_selection.get_distance_sq(selections, mlt_selection.BYTES * Objects.checkIndex(i, selected));
        }

        @Override
        public void close() {
            if (!arena.scope().isAlive()) return;
            candidates.close();
            arena.close();
        }
    }

    /**
     * The lights to draw this frame ({@code mlt_light} list) and what publishing made of each
     * ({@code mlt_published}): the input of {@link Block#publish} and {@link MasonLights#pack}. GL-free.
     */
    public static final class LightBuffer implements AutoCloseable {

        private final NativeArray lights = new NativeArray(mlt_light.BYTES, 32);
        private final NativeArray published = new NativeArray(mlt_published.BYTES, 32);
        private int count;

        private LightBuffer() {
        }

        public static LightBuffer create() {
            requireAvailable();
            return new LightBuffer();
        }

        public void clear() {
            count = 0;
        }

        /**
         * Adds a light: world emission point, tint at full intensity, the radiance at the light, its flicker
         * (period seconds &gt; 0, floor 0..1, loop-elapsed seconds) and its tier.
         *
         * @return its index
         */
        public int add(double x, double y, double z, float r, float g, float b, float peak, float period, float floor,
                       float elapsed, boolean far) {
            int i = count;
            lights.ensure(i + 1, i);
            published.ensure(i + 1, 0);
            MemorySegment s = lights.segment();
            long o = mlt_light.BYTES * i;
            mlt_light.set_position(s, o, 0, x);
            mlt_light.set_position(s, o, 1, y);
            mlt_light.set_position(s, o, 2, z);
            mlt_light.set_color(s, o, 0, r);
            mlt_light.set_color(s, o, 1, g);
            mlt_light.set_color(s, o, 2, b);
            mlt_light.set_peak(s, o, peak);
            mlt_light.set_period(s, o, period);
            mlt_light.set_floor_(s, o, floor);
            mlt_light.set_elapsed(s, o, elapsed);
            mlt_light.set_far(s, o, far ? 1 : 0);
            count = i + 1;
            return i;
        }

        public int count() {
            return count;
        }

        /** Light {@code i}'s near slot (its shadow and bounce slot) after the last publish/pack; -1 = far or dropped. */
        public int slot(int i) {
            return published.segment().get(I32, mlt_published.BYTES * Objects.checkIndex(i, count) + mlt_published.slot);
        }

        /** Light {@code i}'s pulse after the last publish/pack. */
        public float pulse(int i) {
            return published.segment().get(F32, mlt_published.BYTES * Objects.checkIndex(i, count) + mlt_published.pulse);
        }

        MemorySegment lights() {
            return lights.segment();
        }

        MemorySegment published() {
            return published.segment();
        }

        @Override
        public void close() {
            lights.close();
            published.close();
        }
    }

    /**
     * The {@code MasonLights} uniform block ({@code mlt_lights}): one buffer shared by every program that includes
     * {@code /shaders/lighting/point_lights.glsl}. Fill the light list, {@link #publish} once a frame. GL.
     */
    public static final class Block implements AutoCloseable {

        private MemorySegment ptr;
        private final Arena arena = Arena.ofConfined();
        private final MemorySegment frame = arena.allocate(mlt_lights_frame.BYTES, mlt_lights_frame.ALIGN);
        private final LightBuffer lights = new LightBuffer();
        private MemorySegment block;

        private static Block shared;

        private Block(MemorySegment ptr) {
            this.ptr = ptr;
        }

        /**
         * The engine's light block on {@link #BINDING}: every renderer that includes
         * {@code /shaders/lighting/point_lights.glsl} reads it (the model renderer, a game's world). Created on first
         * use with no lights; lives as long as the GL context. Render thread only.
         */
        public static Block shared() {
            if (shared == null || shared.ptr == null) shared = create(BINDING);
            return shared;
        }

        /** {@link #attach(int, int, int)} on the engine's sampler units. */
        public void attach(int program) {
            attach(program, POINT_SHADOW_UNIT, INDIRECT_UNIT);
        }

        /**
         * Creates the block's buffer on uniform-buffer binding point {@code binding} (0..35; 0 is the atmosphere's
         * fog, so a host normally passes 1). Needs the GL context current.
         */
        public static Block create(int binding) {
            requireAvailable();
            ensureGl();
            return new Block(created(LightsAbi.mlt_lights_create(binding), "mlt_lights_create"));
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("lights block closed");
            return ptr;
        }

        public void clearLights() {
            lights.clear();
        }

        /** See {@link LightBuffer#add}. */
        public int addLight(double x, double y, double z, float r, float g, float b, float peak, float period,
                            float floor, float elapsed, boolean far) {
            return lights.add(x, y, z, r, g, b, peak, period, floor, elapsed, far);
        }

        public int lightCount() {
            return lights.count();
        }

        /**
         * Packs and uploads this frame's lights (nothing when the bytes did not change) and binds the buffer.
         *
         * @param radius       every light's reach, blocks (also the shadow views' far plane)
         * @param softCap      the summed torchlight's ceiling, as a multiple of albedo
         * @param nightAmbient lights are fully on at or below this ambient level ..
         * @param dayAmbient   .. and suppressed on sky-exposed surfaces at this one
         */
        public void publish(long originX, long originY, long originZ, float radius, float softCap, float nightAmbient,
                            float dayAmbient) {
            writeFrame(frame, originX, originY, originZ, radius, softCap, nightAmbient, dayAmbient);
            check(LightsAbi.mlt_lights_publish(live(), frame, lights.lights(), lights.count(), lights.published()),
                "mlt_lights_publish");
        }

        /**
         * {@link #publish(long, long, long, float, float, float, float)} of a host's own light list (filled GL-free
         * elsewhere); its {@link LightBuffer#slot} / {@link LightBuffer#pulse} take the results.
         */
        public void publish(LightBuffer list, long originX, long originY, long originZ, float radius, float softCap,
                            float nightAmbient, float dayAmbient) {
            writeFrame(frame, originX, originY, originZ, radius, softCap, nightAmbient, dayAmbient);
            check(LightsAbi.mlt_lights_publish(live(), frame, list.lights(), list.count(), list.published()),
                "mlt_lights_publish");
        }

        /** Light {@code i}'s near slot after the last publish; -1 = far or dropped. */
        public int slot(int i) {
            return lights.slot(i);
        }

        /** Light {@code i}'s pulse after the last publish. */
        public float pulse(int i) {
            return lights.pulse(i);
        }

        /** Sets the header's point-shadow and bounce-light flags (persist across publishes). */
        public void setFlags(boolean shadows, boolean indirect) {
            check(LightsAbi.mlt_lights_set_flags(live(), shadows ? 1 : 0, indirect ? 1 : 0), "mlt_lights_set_flags");
        }

        /** Binds the binding point to the frame's block, or ({@code none}) to an empty one for draws outside the world. */
        public void bind(boolean none) {
            check(LightsAbi.mlt_lights_bind(live(), none ? 1 : 0), "mlt_lights_bind");
        }

        /** Points a linked program's block and its shadow / bounce samplers at this object's binding and units. */
        public void attach(int program, int shadowUnit, int indirectUnit) {
            check(LightsAbi.mlt_lights_attach(live(), program, shadowUnit, indirectUnit), "mlt_lights_attach");
        }

        /** The buffer's GL name. */
        public int buffer() {
            return LightsAbi.mlt_lights_buffer(live());
        }

        /** Buffer uploads since creation. */
        public long uploads() {
            return LightsAbi.mlt_lights_uploads(live());
        }

        /** The last published block, {@link #BLOCK_FLOATS} floats (tests). */
        public void readBlock(float[] out) {
            if (out.length < BLOCK_FLOATS) throw new IllegalArgumentException("readBlock: out needs " + BLOCK_FLOATS);
            if (block == null) block = arena.allocate(F32, BLOCK_FLOATS);
            check(LightsAbi.mlt_lights_block(live(), block), "mlt_lights_block");
            MemorySegment.copy(block, F32, 0, out, 0, BLOCK_FLOATS);
        }

        /** Deletes the buffer; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                LightsAbi.mlt_lights_destroy(ptr);
            } finally {
                ptr = null;
                lights.close();
                arena.close();
            }
        }
    }

    // =============================================================================================
    // 2. Point shadows
    // =============================================================================================

    /** {@code mlt_pshadow_settings}. */
    public record PointShadowSettings(int capacity, int resolution, float radius, float nearPlane, float cubeEdge,
                                      float offsetFactor, float offsetUnits) {

        /** The engine's defaults ({@code mlt_pshadow_settings_default}). */
        public static PointShadowSettings defaults() {
            requireAvailable();
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment s = arena.allocate(mlt_pshadow_settings.BYTES, mlt_pshadow_settings.ALIGN);
                check(LightsAbi.mlt_pshadow_settings_default(s), "mlt_pshadow_settings_default");
                return new PointShadowSettings(mlt_pshadow_settings.get_capacity(s), mlt_pshadow_settings.get_resolution(s), mlt_pshadow_settings.get_radius(s),
                    mlt_pshadow_settings.get_near_plane(s), mlt_pshadow_settings.get_cube_edge(s), mlt_pshadow_settings.get_offset_factor(s),
                    mlt_pshadow_settings.get_offset_units(s));
            }
        }

        void writeTo(MemorySegment s) {
            mlt_pshadow_settings.set_capacity(s, capacity);
            mlt_pshadow_settings.set_resolution(s, resolution);
            mlt_pshadow_settings.set_radius(s, radius);
            mlt_pshadow_settings.set_near_plane(s, nearPlane);
            mlt_pshadow_settings.set_cube_edge(s, cubeEdge);
            mlt_pshadow_settings.set_offset_factor(s, offsetFactor);
            mlt_pshadow_settings.set_offset_units(s, offsetUnits);
            mlt_pshadow_settings.set_reserved(s, 0);
        }
    }

    /**
     * One planned face ({@code mlt_pshadow_view}), reused by {@link PointShadows#view}: valid until the next
     * {@link PointShadows#plan} (the index lists point into the native plan). The arrays are reused, not copied.
     */
    public static final class View {
        private final float[] view = new float[16];
        private final float[] projection = new float[16];
        private final float[] viewProjection = new float[16];
        private boolean refresh;
        private int layer;
        private int cubeCount;
        private int casterCount;
        private MemorySegment cubes = MemorySegment.NULL;
        private MemorySegment casters = MemorySegment.NULL;

        private View() {
        }

        void readFrom(MemorySegment s) {
            MemorySegment.copy(s, F32, mlt_pshadow_view.view, view, 0, 16);
            MemorySegment.copy(s, F32, mlt_pshadow_view.projection, projection, 0, 16);
            MemorySegment.copy(s, F32, mlt_pshadow_view.view_projection, viewProjection, 0, 16);
            refresh = mlt_pshadow_view.get_refresh(s) != 0;
            layer = mlt_pshadow_view.get_layer(s);
            MemorySegment cubePtr = mlt_pshadow_view.get_cubes(s);
            int cc = mlt_pshadow_view.get_cube_count(s);
            cubeCount = cc > 0 && !cubePtr.equals(MemorySegment.NULL) ? cc : 0;
            cubes = cubeCount > 0 ? cubePtr.reinterpret(cubeCount * 4L) : MemorySegment.NULL;
            MemorySegment casterPtr = mlt_pshadow_view.get_casters(s);
            int kc = mlt_pshadow_view.get_caster_count(s);
            casterCount = kc > 0 && !casterPtr.equals(MemorySegment.NULL) ? kc : 0;
            casters = casterCount > 0 ? casterPtr.reinterpret(casterCount * 4L) : MemorySegment.NULL;
        }

        /** Column-major view matrix, render space. */
        public float[] view() {
            return view;
        }

        /** Column-major perspective(90 deg, 1, near plane, radius), GL depth range. */
        public float[] projection() {
            return projection;
        }

        /** projection * view. */
        public float[] viewProjection() {
            return viewProjection;
        }

        /** Whether the face's cached terrain layer is redrawn this frame. */
        public boolean refresh() {
            return refresh;
        }

        /** The depth-array layer: slot * 6 + face. */
        public int layer() {
            return layer;
        }

        /** Terrain cubes this face sees (when it refreshes). */
        public int cubeCount() {
            return cubeCount;
        }

        /** Index {@code i} into the cubes passed (see {@link PointShadows#addCube}). */
        public int cube(int i) {
            return cubes.getAtIndex(I32, Objects.checkIndex(i, cubeCount));
        }

        /** Moving casters this face sees. */
        public int casterCount() {
            return casterCount;
        }

        /** Index {@code i} into the casters passed (see {@link PointShadows#addCaster}). */
        public int caster(int i) {
            return casters.getAtIndex(I32, Objects.checkIndex(i, casterCount));
        }
    }

    /**
     * Cached point-light shadows ({@code mlt_pshadow}): six depth views per near light, terrain cached per light,
     * casters redrawn on a copy every frame. Per frame: fill the cubes and casters, {@link #plan}, then
     * {@link #begin}; for each light and face {@link #terrain} (refreshing lights) and draw the face's cubes,
     * {@link #casters} and draw its casters; {@link #end}. GL-free until {@link #begin}.
     */
    public static final class PointShadows implements AutoCloseable {

        private MemorySegment ptr;
        private final Arena arena = Arena.ofConfined();
        private final MemorySegment settings = arena.allocate(mlt_pshadow_settings.BYTES, mlt_pshadow_settings.ALIGN);
        private final MemorySegment origin = arena.allocate(I64, 3);
        private final MemorySegment positions = arena.allocate(F32, MAX_NEAR * 3L);
        private final MemorySegment viewStruct = arena.allocate(mlt_pshadow_view.BYTES, mlt_pshadow_view.ALIGN);
        private final NativeArray cubes = new NativeArray(mlt_pshadow_cube.BYTES, 256);
        private final NativeArray casters = new NativeArray(mlt_pshadow_caster.BYTES, 64);
        private final View view = new View();
        private int cubeCount;
        private int casterCount;

        private PointShadows(PointShadowSettings initial) {
            initial.writeTo(settings);
            try {
                ptr = created(LightsAbi.mlt_pshadow_create(settings), "mlt_pshadow_create");
            } catch (Throwable t) {
                cubes.close();
                casters.close();
                arena.close();
                throw rethrow(t);
            }
        }

        public static PointShadows create(PointShadowSettings settings) {
            requireAvailable();
            return new PointShadows(settings);
        }

        /** The native {@code mlt_pshadow}, for the engine's terrain pass, which plans and draws the terrain. */
        public MemorySegment pointer() {
            return live();
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("point shadows closed");
            return ptr;
        }

        /** Replaces the settings: a new resolution reallocates at the next begin; any change forgets every cache. */
        public void setSettings(PointShadowSettings next) {
            next.writeTo(settings);
            check(LightsAbi.mlt_pshadow_set_settings(live(), settings), "mlt_pshadow_set_settings");
        }

        public void clearCubes() {
            cubeCount = 0;
        }

        /**
         * Adds a drawable terrain mesh: an identity that changes whenever the mesh does, and its min corner block.
         *
         * @return its index, which {@link View#cube} reports back
         */
        public int addCube(long identity, long minX, long minY, long minZ) {
            int i = cubeCount;
            cubes.ensure(i + 1, i);
            MemorySegment s = cubes.segment();
            long b = mlt_pshadow_cube.BYTES * i;
            mlt_pshadow_cube.set_identity(s, b, identity);
            mlt_pshadow_cube.set_min(s, b, 0, minX);
            mlt_pshadow_cube.set_min(s, b, 1, minY);
            mlt_pshadow_cube.set_min(s, b, 2, minZ);
            cubeCount = i + 1;
            return i;
        }

        public void clearCasters() {
            casterCount = 0;
        }

        /**
         * Adds a moving caster's world bounding sphere.
         *
         * @return its index, which {@link View#caster} reports back
         */
        public int addCaster(double cx, double cy, double cz, float radius) {
            int i = casterCount;
            casters.ensure(i + 1, i);
            MemorySegment s = casters.segment();
            long b = mlt_pshadow_caster.BYTES * i;
            mlt_pshadow_caster.set_center(s, b, 0, cx);
            mlt_pshadow_caster.set_center(s, b, 1, cy);
            mlt_pshadow_caster.set_center(s, b, 2, cz);
            mlt_pshadow_caster.set_radius(s, b, radius);
            mlt_pshadow_caster.set_reserved(s, b, 0);
            casterCount = i + 1;
            return i;
        }

        /**
         * Plans the frame for {@code count} lights (0..capacity) at their RENDER positions (xyz per light, render =
         * world - origin) against the cubes and casters added. GL-free.
         */
        public void plan(long originX, long originY, long originZ, float[] renderPositions, int count) {
            if (count < 0 || count > MAX_NEAR || renderPositions.length < count * 3) {
                throw new IllegalArgumentException("plan: " + count + " lights need " + count * 3 + " floats (max "
                    + MAX_NEAR + " lights)");
            }
            origin.set(I64, 0, originX);
            origin.set(I64, 8, originY);
            origin.set(I64, 16, originZ);
            MemorySegment.copy(renderPositions, 0, positions, F32, 0, count * 3);
            check(LightsAbi.mlt_pshadow_plan(live(), origin, positions, count, cubes.segment(), cubeCount,
                casters.segment(), casterCount), "mlt_pshadow_plan");
        }

        /** The planned view of {@code light} (0..count-1), {@code face} (0..5), into the reused {@link View}. */
        public View view(int light, int face) {
            check(LightsAbi.mlt_pshadow_view_of(live(), light, face, viewStruct), "mlt_pshadow_view_of");
            view.readFrom(viewStruct);
            return view;
        }

        /** Records the plan's refreshed lights as cached without GL (what {@link #end} does), for tests. */
        public void commit() {
            check(LightsAbi.mlt_pshadow_commit(live()), "mlt_pshadow_commit");
        }

        /** Opens the pass (saves the GL state it changes, sets depth state). GL. */
        public void begin() {
            ensureGl();
            check(LightsAbi.mlt_pshadow_begin(live()), "mlt_pshadow_begin");
        }

        /** Binds and clears the cached terrain layer of (light, face); the host then draws its cubes. GL. */
        public void terrain(int light, int face) {
            check(LightsAbi.mlt_pshadow_terrain(live(), light, face), "mlt_pshadow_terrain");
        }

        /** Copies the cached layer into the live one and binds it; the host then draws the face's casters. GL. */
        public void casters(int light, int face) {
            check(LightsAbi.mlt_pshadow_casters(live(), light, face), "mlt_pshadow_casters");
        }

        /**
         * Nothing moving casts into this face this frame: instead of {@link #casters}. Copies the terrain only when
         * the live layer still shows a caster. GL.
         */
        public void noCasters(int light, int face) {
            check(LightsAbi.mlt_pshadow_no_casters(live(), light, face), "mlt_pshadow_no_casters");
        }

        /** Live layers copied from the cached terrain so far (tests, profiling). */
        public long copies() {
            return LightsAbi.mlt_pshadow_copies(live());
        }

        /** Closes the pass: commits, restores the GL state, binds the live array on {@code unit}. GL. */
        public void end(int unit) {
            check(LightsAbi.mlt_pshadow_end(live(), unit), "mlt_pshadow_end");
        }

        /** Binds the live array on {@code unit} (no-op before the first pass). GL. */
        public void bind(int unit) {
            ensureGl();
            check(LightsAbi.mlt_pshadow_bind(live(), unit), "mlt_pshadow_bind");
        }

        /** Forgets every cached terrain layer (a new world, a pause in the pass). */
        public void invalidate() {
            LightsAbi.mlt_pshadow_invalidate(live());
        }

        /** Terrain layers redrawn since creation. */
        public long refreshes() {
            return LightsAbi.mlt_pshadow_refreshes(live());
        }

        /** Frees the depth arrays (the GL context must be current if a pass ran). Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                LightsAbi.mlt_pshadow_destroy(ptr);
            } finally {
                ptr = null;
                cubes.close();
                casters.close();
                arena.close();
            }
        }
    }

    // =============================================================================================
    // 3. Sun cascades
    // =============================================================================================

    /** {@code mlt_sun_settings}; {@code interval} and {@code phase} hold {@link #MAX_CASCADES} entries. */
    public record SunSettings(int cascades, int[] interval, int[] phase, float staleMoveFraction, float staleMoveMin,
                              float staleTurnDot, float fadeStart, float fadeRange, float keyJumpDot) {

        public SunSettings {
            if (interval.length != MAX_CASCADES || phase.length != MAX_CASCADES) {
                throw new IllegalArgumentException("interval and phase need " + MAX_CASCADES + " entries");
            }
            interval = interval.clone();
            phase = phase.clone();
        }

        @Override
        public int[] interval() {
            return interval.clone();
        }

        @Override
        public int[] phase() {
            return phase.clone();
        }

        /** The engine's defaults ({@code mlt_sun_settings_default}). */
        public static SunSettings defaults() {
            requireAvailable();
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment s = arena.allocate(mlt_sun_settings.BYTES, mlt_sun_settings.ALIGN);
                check(LightsAbi.mlt_sun_settings_default(s), "mlt_sun_settings_default");
                int[] interval = new int[MAX_CASCADES];
                int[] phase = new int[MAX_CASCADES];
                MemorySegment.copy(s, I32, mlt_sun_settings.interval, interval, 0, MAX_CASCADES);
                MemorySegment.copy(s, I32, mlt_sun_settings.phase, phase, 0, MAX_CASCADES);
                return new SunSettings(mlt_sun_settings.get_cascades(s), interval, phase, mlt_sun_settings.get_stale_move_fraction(s),
                    mlt_sun_settings.get_stale_move_min(s), mlt_sun_settings.get_stale_turn_dot(s), mlt_sun_settings.get_fade_start(s),
                    mlt_sun_settings.get_fade_range(s), mlt_sun_settings.get_key_jump_dot(s));
            }
        }

        void writeTo(MemorySegment s) {
            mlt_sun_settings.set_cascades(s, cascades);
            MemorySegment.copy(interval, 0, s, I32, mlt_sun_settings.interval, MAX_CASCADES);
            MemorySegment.copy(phase, 0, s, I32, mlt_sun_settings.phase, MAX_CASCADES);
            mlt_sun_settings.set_stale_move_fraction(s, staleMoveFraction);
            mlt_sun_settings.set_stale_move_min(s, staleMoveMin);
            mlt_sun_settings.set_stale_turn_dot(s, staleTurnDot);
            mlt_sun_settings.set_fade_start(s, fadeStart);
            mlt_sun_settings.set_fade_range(s, fadeRange);
            mlt_sun_settings.set_key_jump_dot(s, keyJumpDot);
            mlt_sun_settings.set_reserved(s, 0);
        }
    }

    /** One frame's decision ({@code mlt_sun_plan}), reused by {@link SunSchedule#schedule}. */
    public static final class SunPlan {
        private boolean active;
        private float fade;
        private final boolean[] update = new boolean[MAX_CASCADES];
        private boolean full;

        private SunPlan() {
        }

        void readFrom(MemorySegment s) {
            active = mlt_sun_plan.get_active(s) != 0;
            fade = mlt_sun_plan.get_fade(s);
            for (int i = 0; i < MAX_CASCADES; i++) update[i] = mlt_sun_plan.get_update(s, i) != 0;
            full = mlt_sun_plan.get_full(s) != 0;
        }

        /** Draw the pass this frame. */
        public boolean active() {
            return active;
        }

        /** Shadow strength multiplier from the key light's elevation, 0..1. */
        public float fade() {
            return fade;
        }

        /** Re-render {@code cascade} this frame. */
        public boolean update(int cascade) {
            return update[Objects.checkIndex(cascade, MAX_CASCADES)];
        }

        /** Every cascade refreshes (first frame, pause, key-light jump). */
        public boolean full() {
            return full;
        }
    }

    /** When each sun-shadow cascade re-renders and what it covers ({@code mlt_sun}). GL-free. */
    public static final class SunSchedule implements AutoCloseable {

        private MemorySegment ptr;
        private final Arena arena = Arena.ofConfined();
        private final MemorySegment frame = arena.allocate(mlt_sun_frame.BYTES, mlt_sun_frame.ALIGN);
        private final MemorySegment planStruct = arena.allocate(mlt_sun_plan.BYTES, mlt_sun_plan.ALIGN);
        private final MemorySegment cover = arena.allocate(mlt_sun_cover.BYTES, mlt_sun_cover.ALIGN);
        private final MemorySegment fitted = mlt_cascade.allocate(arena, MAX_CASCADES);
        private final int cascades;
        private final SunPlan plan = new SunPlan();

        private SunSchedule(SunSettings settings) {
            cascades = settings.cascades();
            try {
                MemorySegment s = arena.allocate(mlt_sun_settings.BYTES, mlt_sun_settings.ALIGN);
                settings.writeTo(s);
                ptr = created(LightsAbi.mlt_sun_create(s), "mlt_sun_create");
            } catch (Throwable t) {
                arena.close();
                throw rethrow(t);
            }
        }

        public static SunSchedule create(SunSettings settings) {
            requireAvailable();
            return new SunSchedule(settings);
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("sun schedule closed");
            return ptr;
        }

        /**
         * Decides this frame.
         *
         * @param enabled         the pass is on this frame
         * @param settingsChanged the host's shadow quality or distance changed
         * @param kx              direction toward the key light (any length &gt; 0)
         * @param fx              the viewer's look direction (unit)
         * @param ax              the viewer's world position
         * @param radii           each cascade's current bounding radius (at most {@link #MAX_CASCADES}; missing = 0)
         * @return the reused plan
         */
        public SunPlan schedule(boolean enabled, boolean settingsChanged, float kx, float ky, float kz,
                                float fx, float fy, float fz, double ax, double ay, double az, float[] radii) {
            if (radii.length > MAX_CASCADES) throw new IllegalArgumentException("at most " + MAX_CASCADES + " radii");
            mlt_sun_frame.set_enabled(frame, enabled ? 1 : 0);
            mlt_sun_frame.set_settings_changed(frame, settingsChanged ? 1 : 0);
            mlt_sun_frame.set_key_direction(frame, 0, kx);
            mlt_sun_frame.set_key_direction(frame, 1, ky);
            mlt_sun_frame.set_key_direction(frame, 2, kz);
            mlt_sun_frame.set_forward(frame, 0, fx);
            mlt_sun_frame.set_forward(frame, 1, fy);
            mlt_sun_frame.set_forward(frame, 2, fz);
            mlt_sun_frame.set_anchor(frame, 0, ax);
            mlt_sun_frame.set_anchor(frame, 1, ay);
            mlt_sun_frame.set_anchor(frame, 2, az);
            for (int i = 0; i < MAX_CASCADES; i++) mlt_sun_frame.set_radius(frame, i, i < radii.length ? radii[i] : 0f);
            check(LightsAbi.mlt_sun_schedule(live(), frame, planStruct), "mlt_sun_schedule");
            plan.readFrom(planStruct);
            return plan;
        }

        /**
         * Fits the cascades that are due to the view and expresses the others against this frame's {@link RenderOrigin}.
         * After {@link #schedule}, on an active frame.
         *
         * @param view       the camera's view of render space (rigid)
         * @param projection its perspective
         * @param settings   distance, splits, resolution
         * @param out        one entry a cascade, filled
         */
        public void fit(Matrix4fc view, Matrix4fc projection, ShadowSettings settings, ShadowCascade[] out) {
            if (out.length != cascades) throw new IllegalArgumentException("needs " + cascades + " cascades");
            for (int c = 0; c < 4; c++) {
                for (int r = 0; r < 4; r++) {
                    mlt_sun_cover.set_view(cover, c * 4 + r, view.get(c, r));
                    mlt_sun_cover.set_projection(cover, c * 4 + r, projection.get(c, r));
                }
            }
            mlt_sun_cover.set_origin(cover, 0, RenderOrigin.blockX());
            mlt_sun_cover.set_origin(cover, 1, RenderOrigin.blockY());
            mlt_sun_cover.set_origin(cover, 2, RenderOrigin.blockZ());
            for (int i = 0; i < cascades; i++) mlt_sun_cover.set_split_far(cover, i, settings.splitFar(i));
            mlt_sun_cover.set_near_distance(cover, ShadowSettings.NEAR_DISTANCE);
            mlt_sun_cover.set_caster_backup(cover, settings.casterBackup());
            mlt_sun_cover.set_resolution(cover, settings.resolution());
            check(LightsAbi.mlt_sun_fit(live(), cover, fitted), "mlt_sun_fit");
            for (int i = 0; i < cascades; i++) {
                long at = mlt_cascade.BYTES * i;
                ShadowCascade c = out[i];
                for (int k = 0; k < 16; k++) c.lightViewProjRender.set(k / 4, k % 4, fitted.get(F32, at + 4L * k));
                c.centerRender.set(mlt_cascade.get_center(fitted, at, 0), mlt_cascade.get_center(fitted, at, 1), mlt_cascade.get_center(fitted, at, 2));
                c.radius = mlt_cascade.get_radius(fitted, at);
                c.splitFar = mlt_cascade.get_split_far(fitted, at);
                c.texelWorldSize = mlt_cascade.get_texel(fitted, at);
            }
        }

        /** The next active frame refreshes every cascade (the scene was suspended). */
        public void invalidate() {
            LightsAbi.mlt_sun_invalidate(live());
        }

        @Override
        public void close() {
            if (ptr == null) return;
            try {
                LightsAbi.mlt_sun_destroy(ptr);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }

    // =============================================================================================
    // 4. Indirect (bounce) light
    // =============================================================================================

    /**
     * The per-light bounce volumes and their atlas ({@code mlt_indirect}). Per near light and frame:
     * {@link #check}; when it returns true, classify the {@link #INDIRECT_CELLS} cells from
     * {@link #originX()}.. and {@link #submit} them. GL-free until the first upload.
     */
    public static final class Indirect implements AutoCloseable {

        private MemorySegment ptr;
        private final Arena arena = Arena.ofConfined();
        private final MemorySegment source = arena.allocate(F32, 3);
        private final MemorySegment origin = arena.allocate(I32, 3);
        private final MemorySegment cells = arena.allocate(INDIRECT_CELLS);
        private MemorySegment volume;
        private int originX, originY, originZ;

        private Indirect(MemorySegment ptr) {
            this.ptr = ptr;
        }

        /** @param capacity volumes, 1..INDIRECT_GRID^2 */
        public static Indirect create(int capacity) {
            requireAvailable();
            return new Indirect(created(LightsAbi.mlt_indirect_create(capacity), "mlt_indirect_create"));
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("indirect closed");
            return ptr;
        }

        /** Slots &gt;= count are forgotten. */
        public void retain(int count) {
            MasonLights.check(LightsAbi.mlt_indirect_retain(live(), count), "mlt_indirect_retain");
        }

        /**
         * Whether {@code slot}'s volume must be re-read for a light at world (sx, sy, sz) under the host's world
         * {@code revision}. True sets {@link #originX()}.. and must be followed by {@link #submit} for the slot.
         */
        public boolean check(int slot, float sx, float sy, float sz, long revision) {
            source.set(F32, 0, sx);
            source.set(F32, 4, sy);
            source.set(F32, 8, sz);
            int r;
            r = MasonLights.check(LightsAbi.mlt_indirect_check(live(), slot, source, revision, origin),
                "mlt_indirect_check");
            if (r == 1) {
                originX = origin.get(I32, 0);
                originY = origin.get(I32, 4);
                originZ = origin.get(I32, 8);
            }
            return r == 1;
        }

        /** World x of the volume's cell 0 from the last {@link #check} that returned true. */
        public int originX() {
            return originX;
        }

        public int originY() {
            return originY;
        }

        public int originZ() {
            return originZ;
        }

        /**
         * The cells the last true {@link #check} asked for ({@code cells[(z * 23 + y) * 23 + x]}, CELL_*): rebuilds
         * and uploads the slot when the source or a cell changed.
         *
         * @return true when the volume was rebuilt
         */
        public boolean submit(int slot, byte[] classified, float radius) {
            if (classified.length < INDIRECT_CELLS) {
                throw new IllegalArgumentException("submit: cells need " + INDIRECT_CELLS + " entries");
            }
            MemorySegment.copy(classified, 0, cells, U8, 0, INDIRECT_CELLS);
            tryLoadGl();
            return MasonLights.check(LightsAbi.mlt_indirect_submit(live(), slot, cells, radius),
                "mlt_indirect_submit") == 1;
        }

        /** Binds the atlas (3D R16F, 92 x 92 x 23) on texture {@code unit}. GL; refused before the first upload. */
        public void bind(int unit) {
            ensureGl();
            MasonLights.check(LightsAbi.mlt_indirect_bind(live(), unit), "mlt_indirect_bind");
        }

        /** The slot's last radiance, {@link #INDIRECT_CELLS} floats x fastest (GL-free). */
        public void volume(int slot, float[] out) {
            if (out.length < INDIRECT_CELLS) throw new IllegalArgumentException("volume: out needs " + INDIRECT_CELLS);
            if (volume == null) volume = arena.allocate(F32, INDIRECT_CELLS);
            MasonLights.check(LightsAbi.mlt_indirect_volume(live(), slot, volume), "mlt_indirect_volume");
            MemorySegment.copy(volume, F32, 0, out, 0, INDIRECT_CELLS);
        }

        /** Forgets every slot (a new world); the atlas is kept. */
        public void reset() {
            LightsAbi.mlt_indirect_reset(live());
        }

        /** Volumes rebuilt since creation. */
        public long rebuilds() {
            return LightsAbi.mlt_indirect_rebuilds(live());
        }

        /** Frees the volumes and the atlas (the GL context must be current if one was uploaded). Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                LightsAbi.mlt_indirect_destroy(ptr);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }

    /**
     * Loads GL when a context is current; without one the call stays GL-free and the native side reports
     * {@code MLT_ERR_GL} itself if it has to upload.
     */
    private static void tryLoadGl() {
        if (glLoaded) return;
        try {
            ensureGl();
        } catch (IllegalStateException noContext) {
            // GL-free use (tests): mlt_indirect_submit fails with MLT_ERR_GL only if it must upload.
        }
    }
}
