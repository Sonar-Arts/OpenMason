package com.openmason.engine.rendering;

import com.openmason.engine.cenda.CendaKernels;
import com.openmason.engine.rendering.gl.GlStateGuard;
import com.openmason.engine.rendering.postfx.PostFxSettings;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import com.openmason.engine.rendering.volume.VolumeFrame;
import com.openmason.engine.rendering.volume.VolumeSettings;
import com.openmason.engine.rendering.volume.VolumeSources;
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
 * tone-map pass, the water pass (#124), the volumetrics pass (#112) and the post stack (#127). The passes, their GL objects and their GL state handling are native; this class only resolves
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
    static final int EXPECTED_ABI = 8;

    private static final String FULLSCREEN_VERT = "/shaders/postfx/fullscreen.vert";
    private static final String TRANSMITTANCE_FRAG = "/shaders/sky/atmosphere/transmittance_lut.frag";
    private static final String MULTISCATTER_FRAG = "/shaders/sky/atmosphere/multiscatter_lut.frag";
    private static final String SKYVIEW_FRAG = "/shaders/sky/atmosphere/skyview_lut.frag";
    private static final String TONEMAP_FRAG = "/shaders/postfx/tonemap.frag";
    private static final String UNDERWATER_FRAG = "/shaders/water/underwater.frag";
    private static final String BLOOM_DOWN_FRAG = "/shaders/postfx/bloom_down.frag";
    private static final String BLOOM_UP_FRAG = "/shaders/postfx/bloom_up.frag";
    private static final String AO_FRAG = "/shaders/postfx/ao.frag";
    private static final String AO_BLUR_FRAG = "/shaders/postfx/ao_blur.frag";
    private static final String AO_APPLY_FRAG = "/shaders/postfx/ao_apply.frag";
    private static final String FXAA_FRAG = "/shaders/postfx/fxaa.frag";
    private static final String SMAA_EDGE_VERT = "/shaders/postfx/smaa_edge.vert";
    private static final String SMAA_EDGE_FRAG = "/shaders/postfx/smaa_edge.frag";
    private static final String SMAA_WEIGHT_VERT = "/shaders/postfx/smaa_weight.vert";
    private static final String SMAA_WEIGHT_FRAG = "/shaders/postfx/smaa_weight.frag";
    private static final String SMAA_BLEND_VERT = "/shaders/postfx/smaa_blend.vert";
    private static final String SMAA_BLEND_FRAG = "/shaders/postfx/smaa_blend.frag";
    private static final String TAA_FRAG = "/shaders/postfx/taa.frag";
    private static final String GODRAYS_OCCLUSION_FRAG = "/shaders/postfx/godrays_occlusion.frag";
    private static final String GODRAYS_BLUR_FRAG = "/shaders/postfx/godrays_blur.frag";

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
    private static final MethodHandle WATER_SET_SCENE;
    private static final MethodHandle WATER_DESTROY;
    private static final MethodHandle UW_DEFAULTS;
    private static final MethodHandle UW_FOG;
    private static final MethodHandle UW_CREATE;
    private static final MethodHandle UW_SET_SETTINGS;
    private static final MethodHandle UW_GET_SETTINGS;
    private static final MethodHandle UW_DRAW;
    private static final MethodHandle UW_DRAW_WITH;
    private static final MethodHandle UW_SET_SCENE;
    private static final MethodHandle UW_DESTROY;
    private static final MethodHandle VOL_DEFAULTS;
    private static final MethodHandle VOL_CREATE;
    private static final MethodHandle VOL_SET_SETTINGS;
    private static final MethodHandle VOL_GET_SETTINGS;
    private static final MethodHandle VOL_PROGRAMS;
    private static final MethodHandle VOL_RENDER;
    private static final MethodHandle VOL_LIGHT_BIND;
    private static final MethodHandle VOL_TEXTURES;
    private static final MethodHandle VOL_GPU_BYTES;
    private static final MethodHandle VOL_LAST_BAKE;
    private static final MethodHandle VOL_PROFILE;
    private static final MethodHandle VOL_TIMINGS;
    private static final MethodHandle VOL_SET_SCENE;
    private static final MethodHandle VOL_DESTROY;
    private static final MethodHandle POST_DEFAULTS;
    private static final MethodHandle POST_CREATE;
    private static final MethodHandle POST_SET_SETTINGS;
    private static final MethodHandle POST_GET_SETTINGS;
    private static final MethodHandle POST_SET_LUT;
    private static final MethodHandle POST_AMBIENT_ATTACH;
    private static final MethodHandle POST_BEGIN_FRAME;
    private static final MethodHandle POST_AMBIENT_CAPTURE;
    private static final MethodHandle POST_AO;
    private static final MethodHandle POST_FINISH;
    private static final MethodHandle POST_TEXTURE;
    private static final MethodHandle POST_JITTER;
    private static final MethodHandle POST_DESTROY;
    private static final MethodHandle GR_CREATE;
    private static final MethodHandle GR_APPLY;
    private static final MethodHandle GR_DREW;
    private static final MethodHandle GR_DESTROY;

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
        WATER_SET_SCENE = handle(lookup, "cx_water_set_scene", FunctionDescriptor.of(I32, ADDR, I32, I32));
        WATER_DESTROY = handle(lookup, "cx_water_destroy", FunctionDescriptor.ofVoid(ADDR));
        UW_DEFAULTS = handle(lookup, "cx_underwater_settings_default", FunctionDescriptor.of(I32, ADDR));
        UW_FOG = handle(lookup, "cx_underwater_fog", FunctionDescriptor.of(I32, ADDR, F32, F32, F32, ADDR, ADDR));
        UW_CREATE = handle(lookup, "cx_underwater_create", FunctionDescriptor.of(ADDR, ADDR, ADDR));
        UW_SET_SETTINGS = handle(lookup, "cx_underwater_set_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        UW_GET_SETTINGS = handle(lookup, "cx_underwater_get_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        UW_DRAW = handle(lookup, "cx_underwater_draw", FunctionDescriptor.of(I32, ADDR, ADDR));
        UW_DRAW_WITH = handle(lookup, "cx_underwater_draw_with", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
        UW_SET_SCENE = handle(lookup, "cx_underwater_set_scene", FunctionDescriptor.of(I32, ADDR, I32, I32));
        UW_DESTROY = handle(lookup, "cx_underwater_destroy", FunctionDescriptor.ofVoid(ADDR));
        VOL_DEFAULTS = handle(lookup, "cx_volume_settings_default", FunctionDescriptor.of(I32, ADDR));
        VOL_CREATE = handle(lookup, "cx_volume_create", FunctionDescriptor.of(ADDR, ADDR));
        VOL_SET_SETTINGS = handle(lookup, "cx_volume_set_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        VOL_GET_SETTINGS = handle(lookup, "cx_volume_get_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        VOL_PROGRAMS = handle(lookup, "cx_volume_programs", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        VOL_RENDER = handle(lookup, "cx_volume_render", FunctionDescriptor.of(I32, ADDR, ADDR));
        VOL_LIGHT_BIND = handle(lookup, "cx_volume_light_bind", FunctionDescriptor.of(I32, ADDR, I32, I32, ADDR));
        VOL_TEXTURES = handle(lookup, "cx_volume_textures", FunctionDescriptor.of(I32, ADDR, ADDR));
        VOL_GPU_BYTES = handle(lookup, "cx_volume_gpu_bytes", FunctionDescriptor.of(I64, ADDR));
        VOL_LAST_BAKE = handle(lookup, "cx_volume_last_bake", FunctionDescriptor.of(I32, ADDR));
        VOL_PROFILE = handle(lookup, "cx_volume_profile", FunctionDescriptor.of(I32, ADDR, I32));
        VOL_TIMINGS = handle(lookup, "cx_volume_timings", FunctionDescriptor.of(I32, ADDR, ADDR));
        VOL_SET_SCENE = handle(lookup, "cx_volume_set_scene", FunctionDescriptor.of(I32, ADDR, I32));
        VOL_DESTROY = handle(lookup, "cx_volume_destroy", FunctionDescriptor.ofVoid(ADDR));
        POST_DEFAULTS = handle(lookup, "cx_post_defaults", FunctionDescriptor.of(I32, ADDR));
        POST_CREATE = handle(lookup, "cx_post_create", FunctionDescriptor.of(ADDR, ADDR));
        POST_SET_SETTINGS = handle(lookup, "cx_post_set_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        POST_GET_SETTINGS = handle(lookup, "cx_post_get_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        POST_SET_LUT = handle(lookup, "cx_post_set_lut", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        POST_AMBIENT_ATTACH = handle(lookup, "cx_post_ambient_attach", FunctionDescriptor.of(I32, ADDR, I32, I32, I32));
        POST_BEGIN_FRAME = handle(lookup, "cx_post_begin_frame", FunctionDescriptor.of(I32, ADDR, I32));
        POST_AMBIENT_CAPTURE = handle(lookup, "cx_post_ambient_capture", FunctionDescriptor.of(I32, ADDR, I32, I32));
        POST_AO = handle(lookup, "cx_post_ambient_occlusion", FunctionDescriptor.of(I32, ADDR, ADDR));
        POST_FINISH = handle(lookup, "cx_post_finish", FunctionDescriptor.of(I32, ADDR, ADDR));
        POST_TEXTURE = handle(lookup, "cx_post_texture", FunctionDescriptor.of(I32, ADDR, I32));
        POST_JITTER = handle(lookup, "cx_post_jitter", FunctionDescriptor.of(I32, ADDR, I32, I32, ADDR));
        POST_DESTROY = handle(lookup, "cx_post_destroy", FunctionDescriptor.ofVoid(ADDR));
        GR_CREATE = handle(lookup, "cx_godrays_create", FunctionDescriptor.of(ADDR, ADDR, ADDR, ADDR));
        GR_APPLY = handle(lookup, "cx_godrays_apply", FunctionDescriptor.of(I32, ADDR, ADDR));
        GR_DREW = handle(lookup, "cx_godrays_drew", FunctionDescriptor.of(I32, ADDR));
        GR_DESTROY = handle(lookup, "cx_godrays_destroy", FunctionDescriptor.ofVoid(ADDR));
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
            // Loaded on an older context (tests make several): its table has no compute, this context's may.
            boolean stale = GL.getCapabilities().OpenGL43 && !computeLoaded;
            if ((int) GL_LOADED.invokeExact() != 0 && !stale) return;
            MethodHandle lookup = MethodHandles.lookup().findStatic(CendaRender.class, "procAddress",
                MethodType.methodType(MemorySegment.class, FunctionProvider.class, MemorySegment.class))
                .bindTo(provider);
            MemorySegment getProc = Linker.nativeLinker().upcallStub(lookup, FunctionDescriptor.of(ADDR, ADDR), arena);
            check((int) GL_LOAD.invokeExact(getProc), "cx_gl_load");
            computeLoaded = GL.getCapabilities().OpenGL43;
            if (GlStateGuard.ENABLED) GlStateGuard.enable(true);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Loads GL into the native library if it is not yet (a GL context must be current): for the engine's other
     * native bindings whose GL calls go through the same table ({@code com.openmason.engine.atmosphere}).
     *
     * @throws IllegalStateException when the library is unavailable or there is no context
     */
    public static void requireGl() {
        ensureGl();
    }

    /** The native GL table was loaded on a context that runs compute (GL 4.3). */
    private static boolean computeLoaded;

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
         * The host's own copies of the scene's depth and colour (GL texture names of the viewport's size, such as
         * the frame graph's {@code Pass.sceneDepth()} / {@code sceneColor()}), used from the next {@link #begin} instead of copies the pass
         * takes itself. Set them every frame; {@code (0, 0)} returns to the pass's own.
         */
        public void scene(int depthTexture, int colorTexture) {
            try {
                check((int) WATER_SET_SCENE.invokeExact(live(), depthTexture, colorTexture), "cx_water_set_scene");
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
         * The host's own copies of the scene's depth and colour (GL texture names of the viewport's size, such as
         * the frame graph's {@code Pass.sceneDepth()} / {@code sceneColor()}), used by the draws that follow instead of copies the pass
         * takes itself. Set them every frame; {@code (0, 0)} returns to the pass's own.
         */
        public void scene(int depthTexture, int colorTexture) {
            try {
                check((int) UW_SET_SCENE.invokeExact(live(), depthTexture, colorTexture), "cx_underwater_set_scene");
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

    /** The engine's default volumetrics settings ({@code cx_volume_settings_default}). Needs no GL context. */
    public static VolumeSettings volumeDefaults() {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(VolumeSettings.BYTES, 4);
            check((int) VOL_DEFAULTS.invokeExact(out), "cx_volume_settings_default");
            return VolumeSettings.readFrom(out);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The post stack's defaults ({@code cx_post_defaults}): every effect off. No GL needed.
     *
     * @throws IllegalStateException when the library is unavailable
     */
    public static PostFxSettings postDefaults() {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(PostFxSettings.BYTES, 4);
            check((int) POST_DEFAULTS.invokeExact(out), "cx_post_defaults");
            return PostFxSettings.readFrom(out);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Creates the god-rays pass ({@code cx_godrays_*}, the port of the Java {@code GodRaysEffect}). Needs the GL
     * context current.
     *
     * @throws IllegalStateException when the library is unavailable or a program fails to build
     */
    public static GodRays createGodRays() {
        ensureGl();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment ptr = (MemorySegment) GR_CREATE.invokeExact(source(arena, FULLSCREEN_VERT),
                source(arena, GODRAYS_OCCLUSION_FRAG), source(arena, GODRAYS_BLUR_FRAG));
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_godrays_create: " + lastError());
            return new GodRays(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Creates the post stack ({@code cx_post_*}, #127) from the engine's {@code postfx/} shaders. Needs the GL
     * context current.
     *
     * @throws IllegalStateException when the library is unavailable or a program fails to build
     */
    public static Post createPost() {
        ensureGl();
        try (Arena arena = Arena.ofConfined()) {
            String[] paths = {FULLSCREEN_VERT, TONEMAP_FRAG, BLOOM_DOWN_FRAG, BLOOM_UP_FRAG, AO_FRAG, AO_BLUR_FRAG,
                AO_APPLY_FRAG, FXAA_FRAG, SMAA_EDGE_VERT, SMAA_EDGE_FRAG, SMAA_WEIGHT_VERT, SMAA_WEIGHT_FRAG,
                SMAA_BLEND_VERT, SMAA_BLEND_FRAG, TAA_FRAG};
            MemorySegment struct = arena.allocate(paths.length * 8L, 8);
            for (int i = 0; i < paths.length; i++) struct.set(ValueLayout.ADDRESS, i * 8L, source(arena, paths[i]));
            MemorySegment ptr = (MemorySegment) POST_CREATE.invokeExact(struct);
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_post_create: " + lastError());
            return new Post(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Creates a volumetrics pass for the medium {@code sources} describes: the native side splices the module
     * into the engine's stages and links them. Needs the GL context current.
     *
     * @throws IllegalStateException when the library is unavailable or a program fails to build (the GLSL log is
     *                               in the message)
     */
    public static Volume createVolume(VolumeSources sources) {
        ensureGl();
        try (Arena arena = Arena.ofConfined()) {
            // cx_volume_sources: seven pointers, variant_count (+ padding), four pointers, one pointer.
            MemorySegment struct = arena.allocate(104, 8);
            struct.set(ValueLayout.ADDRESS, 0, source(arena, VolumeSources.VERTEX));
            struct.set(ValueLayout.ADDRESS, 8, source(arena, VolumeSources.MARCH));
            struct.set(ValueLayout.ADDRESS, 16, source(arena, VolumeSources.LIGHT_BAKE));
            struct.set(ValueLayout.ADDRESS, 24, source(arena, VolumeSources.TEMPORAL));
            struct.set(ValueLayout.ADDRESS, 32, source(arena, VolumeSources.COMPOSITE));
            struct.set(ValueLayout.ADDRESS, 40, arena.allocateFrom(sources.module()));
            struct.set(ValueLayout.ADDRESS, 48, arena.allocateFrom(sources.entryModule()));
            int variants = sources.variantDefines().size();
            struct.set(I32, 56, variants);
            for (int i = 0; i < VolumeSources.MAX_VARIANTS; i++) {
                struct.set(ValueLayout.ADDRESS, 64 + i * 8L, i < variants
                    ? arena.allocateFrom(sources.variantDefines().get(i)) : MemorySegment.NULL);
            }
            struct.set(ValueLayout.ADDRESS, 96, arena.allocateFrom(sources.lightDefines()));
            MemorySegment ptr = (MemorySegment) VOL_CREATE.invokeExact(struct);
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_volume_create: " + lastError());
            return new Volume(ptr, variants);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The volumetrics pass ({@code cx_volume_*}, #112): a ray-marched participating medium (clouds, fog banks,
     * smoke) whose density is the host's GLSL module, lit from a light volume the pass bakes a few layers a frame.
     * One {@link #render} a frame marches at reduced resolution, accumulates into a reprojected history and
     * composites over the bound draw framebuffer; every piece of GL state it changes is restored.
     */
    public static final class Volume implements AutoCloseable {

        private MemorySegment ptr;
        private final int variants;
        private final Arena arena = Arena.ofConfined();
        private final MemorySegment frameStruct = arena.allocate(VolumeFrame.BYTES, 8);
        private final MemorySegment settingsStruct = arena.allocate(VolumeSettings.BYTES, 4);
        private final MemorySegment names = arena.allocate(I32, 8);
        private final MemorySegment lightOrigin = arena.allocate(I64, 3);

        private Volume(MemorySegment ptr, int variants) {
            this.ptr = ptr;
            this.variants = variants;
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("volume pass closed");
            return ptr;
        }

        /** Replaces the settings. @throws IllegalStateException when a value is out of range */
        public void settings(VolumeSettings settings) {
            settings.writeTo(settingsStruct);
            try {
                check((int) VOL_SET_SETTINGS.invokeExact(live(), settingsStruct), "cx_volume_set_settings");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** A copy of the current settings. */
        public VolumeSettings settings() {
            try {
                check((int) VOL_GET_SETTINGS.invokeExact(live(), settingsStruct), "cx_volume_get_settings");
                return VolumeSettings.readFrom(settingsStruct);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** How many march variants the pass was built with. */
        public int variants() {
            return variants;
        }

        /**
         * The GL program of march variant {@code variant}, for the host to set its module's uniforms on (they
         * keep their values between frames).
         */
        public int marchProgram(int variant) {
            if (variant < 0 || variant >= variants) throw new IllegalArgumentException("no march variant " + variant);
            return programs()[variant];
        }

        /** The light bake's GL program, which runs the same module. */
        public int lightProgram() {
            return programs()[variants];
        }

        /** The temporal stage's GL program, which runs the entry module. */
        public int temporalProgram() {
            return programs()[variants + 1];
        }

        /** The composite's GL program, which runs the entry module. */
        public int compositeProgram() {
            return programs()[variants + 2];
        }

        private int[] programs() {
            try {
                int n = (int) VOL_PROGRAMS.invokeExact(live(), names, 8);
                if (n < 0) throw new IllegalStateException("cx_volume_programs: " + lastError());
                return names.asSlice(0, n * 4L).toArray(I32);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * The host's own copy of the scene's depth (a GL texture name of the viewport's size, such as the frame
         * graph's {@code Pass.sceneDepth()}), used by the renders that follow instead of a copy the pass takes
         * itself. Set it every frame; 0 returns to the pass's own.
         */
        public void scene(int depthTexture) {
            try {
                check((int) VOL_SET_SCENE.invokeExact(live(), depthTexture), "cx_volume_set_scene");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Runs the stages {@code frame.flags} ask for ({@code cx_volume_render}). */
        public void render(VolumeFrame frame) {
            frame.writeTo(frameStruct);
            try {
                check((int) VOL_RENDER.invokeExact(live(), frameStruct), "cx_volume_render");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * Readies the bound program {@code program} to sample the light volume through
         * {@code /shaders/volume/volume_light.glsl}: sets that file's uniforms and binds the cascades on texture
         * units {@code firstUnit} and {@code firstUnit + 1}, where they stay. The program's render space is the one of
         * the current {@link RenderOrigin}, which may have stepped since the volume was baked (last frame).
         */
        public void bindLight(int program, int firstUnit) {
            bindLight(program, firstUnit, RenderOrigin.blockX(), RenderOrigin.blockY(), RenderOrigin.blockZ());
        }

        /** {@link #bindLight(int, int)} for a render space with another origin (world blocks). */
        public void bindLight(int program, int firstUnit, long originX, long originY, long originZ) {
            lightOrigin.setAtIndex(I64, 0, originX);
            lightOrigin.setAtIndex(I64, 1, originY);
            lightOrigin.setAtIndex(I64, 2, originZ);
            try {
                check((int) VOL_LIGHT_BIND.invokeExact(live(), program, firstUnit, lightOrigin), "cx_volume_light_bind");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * GL texture names: [0] the accumulated buffer drawn this frame (rgb premultiplied light, a
         * transmittance; 0 when nothing was drawn), [1] each pixel's distance to its medium in the red channel
         * (negative where none), [2] and [3] the light volume's cascades.
         */
        public int[] textures() {
            try {
                check((int) VOL_TEXTURES.invokeExact(live(), names), "cx_volume_textures");
                return names.asSlice(0, 16).toArray(I32);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Bytes of GPU memory the pass's textures hold now. */
        public long gpuBytes() {
            try {
                return (long) VOL_GPU_BYTES.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Light-volume layers the last {@link #render} baked. */
        public int lastBake() {
            try {
                return (int) VOL_LAST_BAKE.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Turns the pass's own GPU stage timing on or off ({@code cx_volume_profile}; off by default). */
        public void profile(boolean enable) {
            try {
                check((int) VOL_PROFILE.invokeExact(live(), enable ? 1 : 0), "cx_volume_profile");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * The newest stage times that have come back, milliseconds of GPU time: the light bake, the depth copy
         * and march, the temporal stage, the composite. Zeros until a profiled frame has come back.
         */
        public float[] timings() {
            try {
                check((int) VOL_TIMINGS.invokeExact(live(), names), "cx_volume_timings");
                return names.asSlice(0, 16).toArray(F32);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Deletes the pass's programs and textures; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                VOL_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }

    /**
     * The post stack ({@code cx_post_*}, #127): TAA, bloom, the tone curve (ACES or AgX) and colour grading,
     * screen-space ambient occlusion over the host's ambient capture, and FXAA or SMAA. With every effect off (the
     * defaults) {@link
     * #finish} draws exactly what {@link ToneMap#draw} draws. The frame order and the capture contract are in
     * {@code render.h}; {@link com.openmason.engine.rendering.postfx.PostProcessingPipeline} drives it.
     */
    public static final class Post implements AutoCloseable {

        /** {@code CX_POST_TEXTURE_*}. */
        public static final int TEXTURE_AMBIENT = 0;
        public static final int TEXTURE_AO = 1;
        public static final int TEXTURE_BLOOM = 2;
        public static final int TEXTURE_TAA = 3;
        public static final int TEXTURE_SMAA_EDGES = 4;
        public static final int TEXTURE_SMAA_WEIGHTS = 5;

        private MemorySegment ptr;
        private final Arena arena = Arena.ofConfined();
        private final MemorySegment settingsStruct = arena.allocate(PostFxSettings.BYTES, 4);
        // cx_post_ao_frame: 2 x u32, 2 x i32, 16 floats, u32
        private final MemorySegment aoFrame = arena.allocate(4 * 4 + 16 * 4 + 4, 4);
        // cx_post_frame: u32, 2 x i32, 2 floats, u32, 16 + 16 floats, i32
        private final MemorySegment frame = arena.allocate(156, 4);
        private final MemorySegment jitterOut = arena.allocate(8, 4);

        private Post(MemorySegment ptr) {
            this.ptr = ptr;
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("post stack closed");
            return ptr;
        }

        /** Replaces the settings (the native side clamps them). */
        public void settings(PostFxSettings settings) {
            settings.writeTo(settingsStruct);
            try {
                check((int) POST_SET_SETTINGS.invokeExact(live(), settingsStruct), "cx_post_set_settings");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** A copy of the current (clamped) settings. */
        public PostFxSettings settings() {
            try {
                check((int) POST_GET_SETTINGS.invokeExact(live(), settingsStruct), "cx_post_get_settings");
                return PostFxSettings.readFrom(settingsStruct);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * The grading LUT: {@code size}^3 RGBA8 texels, red fastest, then green, then blue; {@code null} removes
         * it. Needs the GL context current.
         */
        public void lut(byte[] rgba, int size) {
            try (Arena call = Arena.ofConfined()) {
                MemorySegment data = MemorySegment.NULL;
                if (rgba != null) {
                    if (rgba.length < (long) size * size * size * 4) {
                        throw new IllegalArgumentException("a " + size + "^3 LUT needs " + size * size * size * 4
                            + " bytes, got " + rgba.length);
                    }
                    data = call.allocateFrom(ValueLayout.JAVA_BYTE, rgba);
                }
                check((int) POST_SET_LUT.invokeExact(live(), data, rgba == null ? 0 : size), "cx_post_set_lut");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Gives the host's scene framebuffer the ambient capture attachment (after creating or resizing it). */
        public void ambientAttach(int fbo, int width, int height) {
            try {
                check((int) POST_AMBIENT_ATTACH.invokeExact(live(), fbo, width, height), "cx_post_ambient_attach");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Starts a frame (clears the capture when AO is on), after the host cleared its scene target. */
        public void beginFrame(int fbo) {
            try {
                check((int) POST_BEGIN_FRAME.invokeExact(live(), fbo), "cx_post_begin_frame");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Turns the ambient capture on or off for {@code fbo}. */
        public void ambientCapture(int fbo, boolean on) {
            try {
                check((int) POST_AMBIENT_CAPTURE.invokeExact(live(), fbo, on ? 1 : 0), "cx_post_ambient_capture");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * Occludes the captured ambient light in the scene colour ({@code cx_post_ambient_occlusion}); restores
         * every GL state it touches.
         *
         * @param projection the column-major perspective projection the scene was drawn with (16 floats)
         */
        public void ambientOcclusion(int sceneColor, int sceneDepth, int width, int height, float[] projection,
                                     int frameIndex) {
            aoFrame.set(I32, 0, sceneColor);
            aoFrame.set(I32, 4, sceneDepth);
            aoFrame.set(I32, 8, width);
            aoFrame.set(I32, 12, height);
            for (int i = 0; i < 16; i++) aoFrame.set(F32, 16 + i * 4L, projection[i]);
            aoFrame.set(I32, 80, frameIndex);
            try {
                check((int) POST_AO.invokeExact(live(), aoFrame), "cx_post_ambient_occlusion");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * Bloom, the tone curve, the grade and anti-aliasing into the bound draw framebuffer with its viewport.
         * Leaves what {@link ToneMap#draw} leaves. No TAA history this frame.
         */
        public void finish(int sceneColor, int width, int height, float exposure, float nightAdaptation) {
            finish(sceneColor, width, height, exposure, nightAdaptation, 0, null, null, true);
        }

        /**
         * {@link #finish(int, int, int, float, float)} with TAA's inputs ({@code cx_post_frame}): the scene's depth
         * texture, the reprojection (unjittered current NDC to the previous frame's clip space, column-major 16;
         * null = identity), the unjittered projection (16; null = none: {@code taaNear} off) and whether to drop
         * the history. Advances {@link #jitter}'s sequence.
         */
        public void finish(int sceneColor, int width, int height, float exposure, float nightAdaptation,
                           int sceneDepth, float[] reprojection, float[] projection, boolean reset) {
            frame.set(I32, 0, sceneColor);
            frame.set(I32, 4, width);
            frame.set(I32, 8, height);
            frame.set(F32, 12, exposure);
            frame.set(F32, 16, nightAdaptation);
            frame.set(I32, 20, sceneDepth);
            for (int i = 0; i < 16; i++) {
                frame.set(F32, 24 + i * 4L, reprojection != null ? reprojection[i] : (i % 5 == 0 ? 1f : 0f));
                frame.set(F32, 88 + i * 4L, projection != null ? projection[i] : 0f);
            }
            frame.set(I32, 152, reset ? 1 : 0);
            try {
                check((int) POST_FINISH.invokeExact(live(), frame), "cx_post_finish");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * TAA's sub-pixel offset in NDC for the next frame at {@code width} x {@code height} ({@code cx_post_jitter}):
         * draw the scene with {@code translate(x, y, 0) x projection}. (0, 0) while TAA is off.
         */
        public void jitter(int width, int height, float[] out) {
            try {
                check((int) POST_JITTER.invokeExact(live(), width, height, jitterOut), "cx_post_jitter");
            } catch (Throwable t) {
                throw rethrow(t);
            }
            out[0] = jitterOut.get(F32, 0);
            out[1] = jitterOut.get(F32, 4);
        }

        /** A GL texture of the stack's ({@code TEXTURE_*}), 0 if none. */
        public int texture(int which) {
            try {
                return (int) POST_TEXTURE.invokeExact(live(), which);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Deletes the stack's programs and textures; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                POST_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }

    /**
     * Screen-space sun shafts ({@code cx_godrays_*}): the half-resolution sky-glow mask and the radial blur, added
     * into the bound draw framebuffer. Restores the GL state it touches; leaves the viewport at the output's size.
     */
    public static final class GodRays implements AutoCloseable {

        private MemorySegment ptr;
        private final Arena arena = Arena.ofConfined();
        // cx_godrays_frame: 2 x u32, 2 x i32, 16 + 16 floats, 3 + 3 floats, 1 float
        private final MemorySegment frame = arena.allocate((4 + 32 + 7) * 4L, 4);

        private GodRays(MemorySegment ptr) {
            this.ptr = ptr;
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("god rays closed");
            return ptr;
        }

        /**
         * Draws the shafts ({@code cx_godrays_apply}).
         *
         * @param view       column-major view matrix (16 floats)
         * @param projection column-major projection (16 floats)
         * @param sun        toward the sun, then its colour (6 floats)
         * @return whether anything was drawn
         */
        public boolean apply(int sceneDepth, int skyTransmittance, int width, int height, float[] view,
                             float[] projection, float[] sun, float strength) {
            frame.set(I32, 0, sceneDepth);
            frame.set(I32, 4, skyTransmittance);
            frame.set(I32, 8, width);
            frame.set(I32, 12, height);
            for (int i = 0; i < 16; i++) {
                frame.set(F32, 16 + i * 4L, view[i]);
                frame.set(F32, 80 + i * 4L, projection[i]);
            }
            for (int i = 0; i < 6; i++) frame.set(F32, 144 + i * 4L, sun[i]);
            frame.set(F32, 168, strength);
            try {
                check((int) GR_APPLY.invokeExact(live(), frame), "cx_godrays_apply");
                return (int) GR_DREW.invokeExact(live()) != 0;
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Deletes the pass; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                GR_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }
}
