package com.openmason.engine.rendering;

import com.openmason.engine.cenda.CendaKernels;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import com.openmason.engine.rendering.water.UnderwaterFrame;
import com.openmason.engine.rendering.water.UnderwaterSettings;
import com.openmason.engine.rendering.water.WaterFrame;
import com.openmason.engine.rendering.water.WaterSettings;
import org.lwjgl.opengl.GL;
import org.lwjgl.system.FunctionProvider;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.nio.file.Path;

/**
 * FFM binding to Cenda's native render passes ({@code cx_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/render.h}): the physically based sky's look-up tables, the final
 * tone-map pass and the water pass (#124). The passes, their GL objects and their GL state handling are native; this class only resolves
 * the shader sources (engine-core resources, shared with Java-drawn shaders such as {@code sky.frag}), loads GL
 * into the library once (an upcall over LWJGL's GL function provider, i.e. the context the host created) and owns
 * the handles' lifetime.
 *
 * <p>No Java fallback: when the library is missing or fails the {@code cx_abi_version} handshake,
 * {@link #isAvailable()} is false, {@link #unavailableReason()} says why, and creating a pass throws.
 * Everything here runs on the thread whose GL context is current.</p>
 */
public final class CendaRender {

    private static final Logger LOGGER = LoggerFactory.getLogger(CendaRender.class);

    /** Must equal {@code CX_ABI_VERSION} in render.h (build-kernels.sh checks both sides). */
    static final int EXPECTED_ABI = 3;

    private static final String FULLSCREEN_VERT = "/shaders/postfx/fullscreen.vert";
    private static final String TRANSMITTANCE_FRAG = "/shaders/sky/atmosphere/transmittance_lut.frag";
    private static final String MULTISCATTER_FRAG = "/shaders/sky/atmosphere/multiscatter_lut.frag";
    private static final String SKYVIEW_FRAG = "/shaders/sky/atmosphere/skyview_lut.frag";
    private static final String TONEMAP_FRAG = "/shaders/postfx/tonemap.frag";
    private static final String UNDERWATER_FRAG = "/shaders/water/underwater.frag";

    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE;
    private static final MethodHandle LAST_ERROR;
    private static final MethodHandle GL_LOAD;
    private static final MethodHandle GL_LOADED;
    private static final MethodHandle ATM_CREATE;
    private static final MethodHandle ATM_UPDATE;
    private static final MethodHandle ATM_TEXTURES;
    private static final MethodHandle ATM_VIEW_HEIGHT;
    private static final MethodHandle ATM_BIND;
    private static final MethodHandle ATM_UNBIND;
    private static final MethodHandle ATM_DESTROY;
    private static final MethodHandle TM_CREATE;
    private static final MethodHandle TM_DRAW;
    private static final MethodHandle TM_DESTROY;
    private static final MethodHandle WATER_DEFAULTS;
    private static final MethodHandle WATER_PHASES;
    private static final MethodHandle WATER_HEIGHT;
    private static final MethodHandle WATER_CREATE;
    private static final MethodHandle WATER_SET_SETTINGS;
    private static final MethodHandle WATER_GET_SETTINGS;
    private static final MethodHandle WATER_BEGIN;
    private static final MethodHandle WATER_STAGE;
    private static final MethodHandle WATER_FADE;
    private static final MethodHandle WATER_END;
    private static final MethodHandle WATER_TEXTURES;
    private static final MethodHandle WATER_DESTROY;
    private static final MethodHandle UW_DEFAULTS;
    private static final MethodHandle UW_FOG;
    private static final MethodHandle UW_CREATE;
    private static final MethodHandle UW_SET_SETTINGS;
    private static final MethodHandle UW_GET_SETTINGS;
    private static final MethodHandle UW_DRAW;
    private static final MethodHandle UW_DRAW_WITH;
    private static final MethodHandle UW_DESTROY;

    static {
        String failure = null;
        SymbolLookup lookup = null;
        try {
            Path lib = CendaKernels.libraryPath().orElse(null);
            if (lib == null) {
                failure = "Cenda library not found (searched -Dcenda.kernels.path, CENDA_KERNELS_PATH, the build "
                    + "folders and the copy packaged in engine-core); build it with openmason-engine/cenda/build-kernels.sh";
            } else {
                lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                MethodHandle abi = Linker.nativeLinker().downcallHandle(
                    lookup.find("cx_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no render passes (cx_abi_version missing)")),
                    FunctionDescriptor.of(I32));
                int have = (int) abi.invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Cenda render at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                } else {
                    LOGGER.info("Cenda render (ABI {}) loaded from {}", have, lib);
                }
            }
        } catch (Throwable t) {
            failure = "Cenda render failed to load: " + t;
            lookup = null;
        }
        if (failure != null) {
            LOGGER.error("Native render passes unavailable: {}", failure);
        }
        FAILURE = failure;
        LAST_ERROR = handle(lookup, "cx_last_error", FunctionDescriptor.of(ADDR));
        GL_LOAD = handle(lookup, "cx_gl_load", FunctionDescriptor.of(I32, ADDR));
        GL_LOADED = handle(lookup, "cx_gl_loaded", FunctionDescriptor.of(I32));
        ATM_CREATE = handle(lookup, "cx_atmosphere_create", FunctionDescriptor.of(ADDR, ADDR, ADDR, ADDR, ADDR));
        ATM_UPDATE = handle(lookup, "cx_atmosphere_update", FunctionDescriptor.of(I32, ADDR, F32, F32, F32));
        ATM_TEXTURES = handle(lookup, "cx_atmosphere_textures", FunctionDescriptor.of(I32, ADDR, ADDR));
        ATM_VIEW_HEIGHT = handle(lookup, "cx_atmosphere_view_height", FunctionDescriptor.of(F32, ADDR));
        ATM_BIND = handle(lookup, "cx_atmosphere_bind", FunctionDescriptor.of(I32, ADDR, I32, I32));
        ATM_UNBIND = handle(lookup, "cx_atmosphere_unbind", FunctionDescriptor.of(I32, ADDR));
        ATM_DESTROY = handle(lookup, "cx_atmosphere_destroy", FunctionDescriptor.ofVoid(ADDR));
        TM_CREATE = handle(lookup, "cx_tonemap_create", FunctionDescriptor.of(ADDR, ADDR, ADDR));
        TM_DRAW = handle(lookup, "cx_tonemap_draw", FunctionDescriptor.of(I32, ADDR, I32, F32, F32));
        TM_DESTROY = handle(lookup, "cx_tonemap_destroy", FunctionDescriptor.ofVoid(ADDR));
        WATER_DEFAULTS = handle(lookup, "cx_water_settings_default", FunctionDescriptor.of(I32, ADDR));
        WATER_PHASES = handle(lookup, "cx_water_wave_phases", FunctionDescriptor.of(I32, ADDR, I64, I64, ADDR));
        WATER_HEIGHT = handle(lookup, "cx_water_wave_height", FunctionDescriptor.of(F32, ADDR, F64, F64, F32));
        WATER_CREATE = handle(lookup, "cx_water_create", FunctionDescriptor.of(ADDR));
        WATER_SET_SETTINGS = handle(lookup, "cx_water_set_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        WATER_GET_SETTINGS = handle(lookup, "cx_water_get_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        WATER_BEGIN = handle(lookup, "cx_water_begin", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
        WATER_STAGE = handle(lookup, "cx_water_stage", FunctionDescriptor.of(I32, ADDR, I32));
        WATER_FADE = handle(lookup, "cx_water_fade", FunctionDescriptor.of(I32, ADDR, F32));
        WATER_END = handle(lookup, "cx_water_end", FunctionDescriptor.of(I32, ADDR));
        WATER_TEXTURES = handle(lookup, "cx_water_textures", FunctionDescriptor.of(I32, ADDR, ADDR));
        WATER_DESTROY = handle(lookup, "cx_water_destroy", FunctionDescriptor.ofVoid(ADDR));
        UW_DEFAULTS = handle(lookup, "cx_underwater_settings_default", FunctionDescriptor.of(I32, ADDR));
        UW_FOG = handle(lookup, "cx_underwater_fog", FunctionDescriptor.of(I32, ADDR, F32, F32, F32, ADDR, ADDR));
        UW_CREATE = handle(lookup, "cx_underwater_create", FunctionDescriptor.of(ADDR, ADDR, ADDR));
        UW_SET_SETTINGS = handle(lookup, "cx_underwater_set_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        UW_GET_SETTINGS = handle(lookup, "cx_underwater_get_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        UW_DRAW = handle(lookup, "cx_underwater_draw", FunctionDescriptor.of(I32, ADDR, ADDR));
        UW_DRAW_WITH = handle(lookup, "cx_underwater_draw_with", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
        UW_DESTROY = handle(lookup, "cx_underwater_destroy", FunctionDescriptor.ofVoid(ADDR));
    }

    private CendaRender() {
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd) {
        if (lookup == null) return null;
        return lookup.find(name)
            .map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("Cenda render symbol missing: " + name));
    }

    /** True when the native render passes loaded and passed their handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native render passes are unavailable, or null when they are available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    private static String lastError() {
        try {
            MemorySegment text = (MemorySegment) LAST_ERROR.invokeExact();
            return text.reinterpret(4096).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    private static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }

    private static void check(int result, String call) {
        if (result != 0) throw new IllegalStateException(call + " failed (" + result + "): " + lastError());
    }

    /**
     * Loads GL into the library once; a GL context must be current. The library resolves its entry points through
     * an upcall to LWJGL's function provider for that context, alive only for the {@code cx_gl_load} call.
     */
    private static void ensureGl() {
        if (!isAvailable()) throw new IllegalStateException(FAILURE);
        FunctionProvider provider = GL.getFunctionProvider();
        if (provider == null) throw new IllegalStateException("no GL context: LWJGL's GL is not initialised");
        try (Arena arena = Arena.ofConfined()) {
            if ((int) GL_LOADED.invokeExact() != 0) return;
            MethodHandle lookup = MethodHandles.lookup().findStatic(CendaRender.class, "procAddress",
                MethodType.methodType(MemorySegment.class, FunctionProvider.class, MemorySegment.class))
                .bindTo(provider);
            MemorySegment getProc = Linker.nativeLinker().upcallStub(lookup, FunctionDescriptor.of(ADDR, ADDR), arena);
            check((int) GL_LOAD.invokeExact(getProc), "cx_gl_load");
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The upcall cx_gl_load resolves through: a GL entry point's address in the current context, or NULL. */
    private static MemorySegment procAddress(FunctionProvider provider, MemorySegment name) {
        return MemorySegment.ofAddress(provider.getFunctionAddress(name.reinterpret(256).getString(0)));
    }

    /**
     * Creates the atmosphere's look-up tables (Earth's atmosphere); they are drawn on the first
     * {@link Atmosphere#update}. Needs the GL context current.
     *
     * @throws IllegalStateException when the library is unavailable or a pass fails to build
     */
    public static Atmosphere createAtmosphere() {
        ensureGl();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment ptr = (MemorySegment) ATM_CREATE.invokeExact(
                source(arena, FULLSCREEN_VERT), source(arena, TRANSMITTANCE_FRAG),
                source(arena, MULTISCATTER_FRAG), source(arena, SKYVIEW_FRAG));
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_atmosphere_create: " + lastError());
            return new Atmosphere(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Creates the final tone-map pass ({@code postfx/tonemap.frag}). Needs the GL context current.
     *
     * @throws IllegalStateException when the library is unavailable or the pass fails to build
     */
    public static ToneMap createToneMap() {
        ensureGl();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment ptr = (MemorySegment) TM_CREATE.invokeExact(
                source(arena, FULLSCREEN_VERT), source(arena, TONEMAP_FRAG));
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_tonemap_create: " + lastError());
            return new ToneMap(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private static MemorySegment source(Arena arena, String path) {
        return arena.allocateFrom(ShaderResourceLoader.load(path));
    }

    /**
     * The physically based sky's look-up tables (Hillaire 2020): transmittance and multiple scattering, drawn when
     * the atmosphere changes, and the sun's and the moon's sky views, drawn every {@link #update}.
     */
    public static final class Atmosphere implements AutoCloseable {

        private MemorySegment ptr;

        private Atmosphere(MemorySegment ptr) {
            this.ptr = ptr;
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("atmosphere closed");
            return ptr;
        }

        /**
         * Brings the tables up to date for this frame. Restores the GL state it changes.
         *
         * @param sunDirY        the sun direction's up component
         * @param moonDirY       the moon direction's up component
         * @param viewAltitudeKm the eye's height above the planet's surface, km (at least 1 m is used)
         */
        public void update(float sunDirY, float moonDirY, float viewAltitudeKm) {
            try {
                check((int) ATM_UPDATE.invokeExact(live(), sunDirY, moonDirY, viewAltitudeKm), "cx_atmosphere_update");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * Readies the bound program to sample the sky: the atmosphere uniforms, {@code viewHeight}, and the
         * samplers {@code transmittanceLut}, {@code sunSkyView}, {@code moonSkyView} on units
         * {@code firstUnit .. firstUnit + 2}, with the tables bound there. Undo with {@link #unbind()}.
         */
        public void bind(int programId, int firstUnit) {
            try {
                check((int) ATM_BIND.invokeExact(live(), programId, firstUnit), "cx_atmosphere_bind");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Restores the texture bindings and the active unit {@link #bind} replaced. */
        public void unbind() {
            try {
                check((int) ATM_UNBIND.invokeExact(live()), "cx_atmosphere_unbind");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** The viewer's distance from the planet's centre the last update used, km. */
        public float viewHeight() {
            try {
                return (float) ATM_VIEW_HEIGHT.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** The tables' GL textures: transmittance, sun sky view, moon sky view, multiple scattering. */
        public int[] textures() {
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment out = arena.allocate(I32, 4);
                check((int) ATM_TEXTURES.invokeExact(live(), out), "cx_atmosphere_textures");
                return out.toArray(I32);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Deletes the tables and passes; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                ATM_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
            } finally {
                ptr = null;
            }
        }
    }

    /** The final pass: the HDR scene to the display through exposure, the night grade and the ACES curve. */
    public static final class ToneMap implements AutoCloseable {

        private MemorySegment ptr;

        private ToneMap(MemorySegment ptr) {
            this.ptr = ptr;
        }

        /**
         * Draws {@code sceneTexture} into the bound framebuffer. Leaves depth test, depth writes and blending
         * off, unit 0 active with no texture, no program and no vertex array bound.
         */
        public void draw(int sceneTexture, float exposure, float nightAdaptation) {
            if (ptr == null) throw new IllegalStateException("tone map closed");
            try {
                check((int) TM_DRAW.invokeExact(ptr, sceneTexture, exposure, nightAdaptation), "cx_tonemap_draw");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Deletes the pass; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                TM_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
            } finally {
                ptr = null;
            }
        }
    }

    private static void requireAvailable() {
        if (!isAvailable()) throw new IllegalStateException(FAILURE);
    }

    /**
     * The engine's default water look ({@code cx_water_settings_default}): clear temperate sea water. Needs no
     * GL context.
     *
     * @throws IllegalStateException when the library is unavailable
     */
    public static WaterSettings waterDefaults() {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(WaterSettings.BYTES, 4);
            check((int) WATER_DEFAULTS.invokeExact(out), "cx_water_settings_default");
            return WaterSettings.readFrom(out);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Each wave's phase at an exact int64 render origin ({@code cx_water_wave_phases}), as the pass hands the
     * shaders: {@link WaterSettings#MAX_WAVES} values, zero past the wave count. Needs no GL context.
     */
    public static float[] waterWavePhases(WaterSettings settings, long originX, long originZ) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocate(WaterSettings.BYTES, 4);
            settings.writeTo(in);
            MemorySegment out = arena.allocate(F32, WaterSettings.MAX_WAVES);
            check((int) WATER_PHASES.invokeExact(in, originX, originZ, out), "cx_water_wave_phases");
            return out.toArray(F32);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The waves' displacement of the surface at world (x, z) at {@code time}, blocks
     * ({@code cx_water_wave_height}): what the vertex stage adds before it clamps a cell's surface. Needs no GL
     * context.
     */
    public static float waterWaveHeight(WaterSettings settings, double x, double z, float time) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocate(WaterSettings.BYTES, 4);
            settings.writeTo(in);
            return (float) WATER_HEIGHT.invokeExact(in, x, z, time);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Creates the water pass with the default settings. Needs the GL context current.
     *
     * @throws IllegalStateException when the library is unavailable
     */
    public static Water createWater() {
        ensureGl();
        try {
            MemorySegment ptr = (MemorySegment) WATER_CREATE.invokeExact();
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_water_create: " + lastError());
            return new Water(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The water pass ({@code cx_water_*}): a single-layer water surface shaded opaque from copies of the scene
     * behind it. It brackets the host's own draws of its water meshes:
     * <pre>{@code
     * water.begin(program.getProgramId(), frame);   // scene copies, GL state, uniforms; the depth stage
     * drawWaterMeshes();                            // nearest surface into the depth buffer
     * water.colorStage();
     * drawWaterMeshes();                            // exactly one water layer is shaded
     * water.end();                                  // GL state restored
     * }</pre>
     * The program is the host's: {@link WaterShaderSource#fragment} linked with the vertex stage of its water
     * meshes. Between {@code begin} and {@code end} it is current, so the host may set its hooks' uniforms.
     */
    public static final class Water implements AutoCloseable {

        /** {@code CX_WATER_STAGE_DEPTH}. */
        public static final int STAGE_DEPTH = 0;
        /** {@code CX_WATER_STAGE_COLOR}. */
        public static final int STAGE_COLOR = 1;

        private MemorySegment ptr;
        private final Arena arena = Arena.ofConfined();
        private final MemorySegment frameStruct = arena.allocate(WaterFrame.BYTES, 8);
        private final MemorySegment settingsStruct = arena.allocate(WaterSettings.BYTES, 4);

        private Water(MemorySegment ptr) {
            this.ptr = ptr;
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("water pass closed");
            return ptr;
        }

        /** Replaces the look. @throws IllegalStateException when a value is out of range */
        public void settings(WaterSettings settings) {
            settings.writeTo(settingsStruct);
            try {
                check((int) WATER_SET_SETTINGS.invokeExact(live(), settingsStruct), "cx_water_set_settings");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** A copy of the current look. */
        public WaterSettings settings() {
            try {
                check((int) WATER_GET_SETTINGS.invokeExact(live(), settingsStruct), "cx_water_get_settings");
                return WaterSettings.readFrom(settingsStruct);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * Starts the pass in the depth stage: copies the bound draw framebuffer's colour and depth, binds the
         * copies on the frame's two units, makes {@code programId} current and sets the pass's uniforms on it.
         */
        public void begin(int programId, WaterFrame frame) {
            frame.writeTo(frameStruct);
            try {
                check((int) WATER_BEGIN.invokeExact(live(), programId, frameStruct), "cx_water_begin");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Switches to the colour stage (after the depth round of draws). */
        public void colorStage() {
            stage(STAGE_COLOR);
        }

        /** Switches the stage: {@link #STAGE_DEPTH} or {@link #STAGE_COLOR}. */
        public void stage(int stage) {
            try {
                check((int) WATER_STAGE.invokeExact(live(), stage), "cx_water_stage");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Sets the LOD dissolve of the draws that follow: 1 = solid. */
        public void fade(float fade) {
            try {
                check((int) WATER_FADE.invokeExact(live(), fade), "cx_water_fade");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Ends the pass and restores the GL state {@link #begin} changed. */
        public void end() {
            try {
                check((int) WATER_END.invokeExact(live()), "cx_water_end");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** The scene copies' GL textures: depth, colour (0 before the first {@link #begin}). */
        public int[] textures() {
            try (Arena scratch = Arena.ofConfined()) {
                MemorySegment out = scratch.allocate(I32, 2);
                check((int) WATER_TEXTURES.invokeExact(live(), out), "cx_water_textures");
                return out.toArray(I32);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Deletes the pass's scene copies; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                WATER_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }

    /** The engine's default underwater look ({@code cx_underwater_settings_default}). Needs no GL context. */
    public static UnderwaterSettings underwaterDefaults() {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(UnderwaterSettings.BYTES, 4);
            check((int) UW_DEFAULTS.invokeExact(out), "cx_underwater_settings_default");
            return UnderwaterSettings.readFrom(out);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * What {@code distance} blocks of water do along a ray from an eye {@code eyeDepth} blocks under the surface,
     * looking along a direction whose up component is {@code dirY} ({@code cx_underwater_fog}): the closed form
     * the pass shades with. Needs no GL context.
     *
     * @return six values: the share of the light behind that arrives (r, g, b), then the light the water adds as
     *         a multiple of the lit scatter colour (r, g, b)
     */
    public static float[] underwaterFog(UnderwaterSettings settings, float eyeDepth, float dirY, float distance) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocate(UnderwaterSettings.BYTES, 4);
            settings.writeTo(in);
            MemorySegment out = arena.allocate(F32, 6);
            check((int) UW_FOG.invokeExact(in, eyeDepth, dirY, distance, out, out.asSlice(12)), "cx_underwater_fog");
            return out.toArray(F32);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Creates the underwater pass ({@code water/underwater.frag}) with the default settings. Needs the GL context
     * current.
     *
     * @throws IllegalStateException when the library is unavailable or the pass fails to build
     */
    public static Underwater createUnderwater() {
        ensureGl();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment ptr = (MemorySegment) UW_CREATE.invokeExact(
                source(arena, FULLSCREEN_VERT), source(arena, UNDERWATER_FRAG));
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_underwater_create: " + lastError());
            return new Underwater(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The underwater pass ({@code cx_underwater_*}): one full-screen pass over the finished scene while the eye is
     * under a water surface - extinction and in-scattered daylight along every eye ray, caustics on what lies
     * under the surface, shafts of sunlight. A host that runs it turns its own underwater fog off.
     */
    public static final class Underwater implements AutoCloseable {

        private MemorySegment ptr;
        private final Arena arena = Arena.ofConfined();
        private final MemorySegment frameStruct = arena.allocate(UnderwaterFrame.BYTES, 8);
        private final MemorySegment settingsStruct = arena.allocate(UnderwaterSettings.BYTES, 4);

        private Underwater(MemorySegment ptr) {
            this.ptr = ptr;
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("underwater pass closed");
            return ptr;
        }

        /** Replaces the look. @throws IllegalStateException when a value is out of range */
        public void settings(UnderwaterSettings settings) {
            settings.writeTo(settingsStruct);
            try {
                check((int) UW_SET_SETTINGS.invokeExact(live(), settingsStruct), "cx_underwater_set_settings");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** A copy of the current look. */
        public UnderwaterSettings settings() {
            try {
                check((int) UW_GET_SETTINGS.invokeExact(live(), settingsStruct), "cx_underwater_get_settings");
                return UnderwaterSettings.readFrom(settingsStruct);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * Copies the bound draw framebuffer's colour and depth and redraws the colour through the pass. Restores
         * the GL state it changes; depth is not written.
         */
        public void draw(UnderwaterFrame frame) {
            frame.writeTo(frameStruct);
            try {
                check((int) UW_DRAW.invokeExact(live(), frameStruct), "cx_underwater_draw");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * {@link #draw(UnderwaterFrame)} through a program the host linked from
         * {@link com.openmason.engine.rendering.water.UnderwaterShaderSource} with its hooks spliced in, and on
         * which it has set its hooks' uniforms. The pass sets its own uniforms on it by name.
         *
         * @param program the linked GL program
         */
        public void draw(int program, UnderwaterFrame frame) {
            if (program == 0) throw new IllegalArgumentException("no program (use draw(frame) for the pass's own)");
            frame.writeTo(frameStruct);
            try {
                check((int) UW_DRAW_WITH.invokeExact(live(), program, frameStruct), "cx_underwater_draw_with");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Deletes the pass; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                UW_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }
}
