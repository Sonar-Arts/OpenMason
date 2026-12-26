package com.openmason.engine.atmosphere;

import com.openmason.engine.cenda.CendaKernels;
import com.openmason.engine.rendering.CendaRender;
import org.joml.Vector3fc;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.file.Path;

/**
 * FFM binding for the engine's native atmosphere ({@code mason/atmosphere.h}, {@code matm_*}, OpenMason #125): the
 * day/night and celestial cycle model ({@link CelestialModel}, {@link CelestialClock}, {@link SkyModel}) and the
 * fog model ({@link Fog}, GLSL {@code /shaders/atmosphere/fog.glsl}). The model, its arithmetic and the fog's
 * uniform buffer are native, as is the map its ground fog lies on ({@link FogMap}); this class resolves the symbols, checks the handshake and marshals structs.
 *
 * <p>No Java fallback: when the library is missing or its ABI differs, every call throws
 * {@link IllegalStateException} with {@link #unavailableReason()}. Only the fog's buffer needs a GL context;
 * the rest runs on a server.
 */
public final class MasonAtmosphere {

    private static final Logger LOGGER = LoggerFactory.getLogger(MasonAtmosphere.class);

    /** Must equal {@code MATM_ABI_VERSION} in atmosphere.h (build-kernels.sh checks both sides). */
    static final int EXPECTED_ABI = 3;

    /** {@code MATM_ERR_ARG}, {@code MATM_ERR_RANGE}: the caller's value was refused. */
    private static final int ERR_ARG = -1, ERR_RANGE = -2;
    /** {@code MATM_FOG_BLOCK_FLOATS}. */
    public static final int FOG_BLOCK_FLOATS = 80;

    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE;
    private static final MethodHandle LAST_ERROR;
    private static final MethodHandle CEL_DEFAULTS;
    private static final MethodHandle CEL_CHECK;
    static final MethodHandle CEL_AT;
    static final MethodHandle CEL_SKY_ANGLE;
    static final MethodHandle CEL_DIRECTION;
    static final MethodHandle CEL_POLE;
    static final MethodHandle MOON_PHASE;
    private static final MethodHandle MOON_ELONGATION;
    private static final MethodHandle MOON_ILLUMINATED;
    private static final MethodHandle MOON_BRIGHTNESS;
    static final MethodHandle CLOCK_MAX_TOTAL;
    static final MethodHandle CLOCK_INIT;
    static final MethodHandle CLOCK_ADVANCE;
    static final MethodHandle CLOCK_SET;
    static final MethodHandle CLOCK_SET_TIME_OF_DAY;
    static final MethodHandle CLOCK_SET_SPEED;
    static final MethodHandle CLOCK_NUDGE;
    private static final MethodHandle TRACK_EVAL;
    private static final MethodHandle SKY_AT;
    private static final MethodHandle SKY_VEILED;
    private static final MethodHandle SEA_HORIZON;
    private static final MethodHandle SUNSET_WEIGHT;
    private static final MethodHandle FOG_DEFAULTS;
    private static final MethodHandle FOG_BLOCK;
    private static final MethodHandle FOG_EVAL;
    private static final MethodHandle FOG_LAYER_DEPTH;
    private static final MethodHandle FOG_GROUND_EVAL;
    static final MethodHandle FOG_MAP_CREATE;
    static final MethodHandle FOG_MAP_DESTROY;
    static final MethodHandle FOG_MAP_MOVE;
    static final MethodHandle FOG_MAP_COMMIT;
    private static final MethodHandle FOG_CREATE;
    private static final MethodHandle FOG_SET_SETTINGS;
    private static final MethodHandle FOG_GET_SETTINGS;
    private static final MethodHandle FOG_UPDATE;
    private static final MethodHandle FOG_ATTACH;
    private static final MethodHandle FOG_BUFFER;
    private static final MethodHandle FOG_UPLOADS;
    private static final MethodHandle FOG_DESTROY;

    static {
        String failure = null;
        SymbolLookup lookup = null;
        try {
            Path lib = CendaKernels.libraryPath().orElse(null);
            if (lib == null) {
                failure = "Open Mason native library not found (searched -Dcenda.kernels.path, CENDA_KERNELS_PATH, the "
                    + "build folders and the copy packaged in engine-core); build it with openmason-engine/cenda/build-kernels.sh";
            } else {
                lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                MethodHandle abi = Linker.nativeLinker().downcallHandle(
                    lookup.find("matm_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no atmosphere (matm_abi_version missing)")),
                    FunctionDescriptor.of(I32));
                int have = (int) abi.invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Mason atmosphere at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                } else {
                    LOGGER.info("Mason atmosphere (ABI {}) loaded from {}", have, lib);
                }
            }
        } catch (Throwable t) {
            failure = "Mason atmosphere failed to load: " + t;
            lookup = null;
        }
        FAILURE = failure;
        LAST_ERROR = handle(lookup, "matm_last_error", FunctionDescriptor.of(ADDR));
        CEL_DEFAULTS = handle(lookup, "matm_celestial_settings_default", FunctionDescriptor.of(I32, ADDR));
        CEL_CHECK = handle(lookup, "matm_celestial_settings_check", FunctionDescriptor.of(I32, ADDR));
        CEL_AT = handle(lookup, "matm_celestial_at", FunctionDescriptor.of(I32, ADDR, I64, ADDR));
        CEL_SKY_ANGLE = handle(lookup, "matm_celestial_sky_angle", FunctionDescriptor.of(F32, ADDR, F32));
        CEL_DIRECTION = handle(lookup, "matm_celestial_direction", FunctionDescriptor.of(I32, ADDR, F32, ADDR));
        CEL_POLE = handle(lookup, "matm_celestial_pole", FunctionDescriptor.of(I32, ADDR, ADDR));
        MOON_PHASE = handle(lookup, "matm_moon_phase", FunctionDescriptor.of(F32, ADDR, I64, I64));
        MOON_ELONGATION = handle(lookup, "matm_moon_elongation", FunctionDescriptor.of(F32, F32));
        MOON_ILLUMINATED = handle(lookup, "matm_moon_illuminated", FunctionDescriptor.of(F32, F32));
        MOON_BRIGHTNESS = handle(lookup, "matm_moon_brightness", FunctionDescriptor.of(F32, F32));
        CLOCK_MAX_TOTAL = handle(lookup, "matm_clock_max_total", FunctionDescriptor.of(I64, ADDR));
        CLOCK_INIT = handle(lookup, "matm_clock_init", FunctionDescriptor.of(I32, ADDR, ADDR, I64));
        CLOCK_ADVANCE = handle(lookup, "matm_clock_advance", FunctionDescriptor.of(I32, ADDR, ADDR, F32));
        CLOCK_SET = handle(lookup, "matm_clock_set", FunctionDescriptor.of(I32, ADDR, ADDR, I64));
        CLOCK_SET_TIME_OF_DAY = handle(lookup, "matm_clock_set_time_of_day", FunctionDescriptor.of(I32, ADDR, ADDR, I64));
        CLOCK_SET_SPEED = handle(lookup, "matm_clock_set_speed", FunctionDescriptor.of(I32, ADDR, ADDR, F32));
        CLOCK_NUDGE = handle(lookup, "matm_clock_nudge", FunctionDescriptor.of(I32, ADDR, ADDR, I64, I64, F32));
        TRACK_EVAL = handle(lookup, "matm_track_eval", FunctionDescriptor.of(I32, ADDR, F32, ADDR));
        SKY_AT = handle(lookup, "matm_sky_at", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR));
        SKY_VEILED = handle(lookup, "matm_sky_veiled", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR));
        SEA_HORIZON = handle(lookup, "matm_sea_horizon", FunctionDescriptor.of(F32, F32, F32));
        SUNSET_WEIGHT = handle(lookup, "matm_sunset_weight", FunctionDescriptor.of(F32, F32, ADDR, ADDR));
        FOG_DEFAULTS = handle(lookup, "matm_fog_settings_default", FunctionDescriptor.of(I32, ADDR));
        FOG_BLOCK = handle(lookup, "matm_fog_block", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR));
        FOG_EVAL = handle(lookup, "matm_fog_eval", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR, ADDR));
        FOG_LAYER_DEPTH = handle(lookup, "matm_fog_layer_depth", FunctionDescriptor.of(F32, ADDR, ADDR, ADDR));
        FOG_GROUND_EVAL = handle(lookup, "matm_fog_ground_eval",
            FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR, F32, ADDR, ADDR));
        FOG_MAP_CREATE = handle(lookup, "matm_fog_map_create", FunctionDescriptor.of(ADDR, I32, F32));
        FOG_MAP_DESTROY = handle(lookup, "matm_fog_map_destroy", FunctionDescriptor.ofVoid(ADDR));
        FOG_MAP_MOVE = handle(lookup, "matm_fog_map_move", FunctionDescriptor.of(I32, ADDR, I64, I64, I32, ADDR));
        FOG_MAP_COMMIT = handle(lookup, "matm_fog_map_commit", FunctionDescriptor.of(I32, ADDR));
        FOG_CREATE = handle(lookup, "matm_fog_create", FunctionDescriptor.of(ADDR, I32));
        FOG_SET_SETTINGS = handle(lookup, "matm_fog_set_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        FOG_GET_SETTINGS = handle(lookup, "matm_fog_get_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        FOG_UPDATE = handle(lookup, "matm_fog_update", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR));
        FOG_ATTACH = handle(lookup, "matm_fog_attach", FunctionDescriptor.of(I32, ADDR, I32));
        FOG_BUFFER = handle(lookup, "matm_fog_buffer", FunctionDescriptor.of(I32, ADDR));
        FOG_UPLOADS = handle(lookup, "matm_fog_uploads", FunctionDescriptor.of(I64, ADDR));
        FOG_DESTROY = handle(lookup, "matm_fog_destroy", FunctionDescriptor.ofVoid(ADDR));
    }

    private MasonAtmosphere() {
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd) {
        if (lookup == null) return null;
        return lookup.find(name)
            .map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("Mason atmosphere symbol missing: " + name));
    }

    /** True when the native atmosphere loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native atmosphere is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static void requireAvailable() {
        if (!isAvailable()) throw new IllegalStateException(FAILURE);
    }

    static String lastError() {
        try {
            MemorySegment text = (MemorySegment) LAST_ERROR.invokeExact();
            return text.reinterpret(4096).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }

    /**
     * A refused value ({@code MATM_ERR_ARG}, {@code MATM_ERR_RANGE}) is the caller's
     * {@link IllegalArgumentException} with the native reason; anything else is an {@link IllegalStateException}.
     */
    static void check(int result, String call) {
        if (result == 0) return;
        if (result == ERR_ARG || result == ERR_RANGE) throw new IllegalArgumentException(lastError());
        throw new IllegalStateException(call + " failed (" + result + "): " + lastError());
    }

    /** A plain world ({@code matm_celestial_settings_default}): a starting point for the host's own values. */
    public static CelestialSettings celestialDefaults() {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(CelestialSettings.BYTES, 8);
            check((int) CEL_DEFAULTS.invokeExact(out), "matm_celestial_settings_default");
            return CelestialSettings.readFrom(out);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** @throws IllegalArgumentException naming the first field of {@code settings} outside its range */
    static void checkCelestial(MemorySegment settings) {
        requireAvailable();
        try {
            check((int) CEL_CHECK.invokeExact(settings), "matm_celestial_settings_check");
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The angle from sun to moon at {@code phase}, radians: 2 pi x phase. */
    public static float moonElongation(float phase) {
        requireAvailable();
        try {
            return (float) MOON_ELONGATION.invokeExact(phase);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The share of the moon's disc that is sunlit at {@code phase}, 0 (new) to 1 (full). */
    public static float moonIlluminated(float phase) {
        requireAvailable();
        try {
            return (float) MOON_ILLUMINATED.invokeExact(phase);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The moon's light at {@code phase} relative to a full moon (1): the observed lunar phase curve. */
    public static float moonBrightness(float phase) {
        requireAvailable();
        try {
            return (float) MOON_BRIGHTNESS.invokeExact(phase);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    static float[] trackEval(MemorySegment track, float x, Arena arena) {
        requireAvailable();
        try {
            MemorySegment out = arena.allocate(F32, 3);
            check((int) TRACK_EVAL.invokeExact(track, x, out), "matm_track_eval");
            return out.toArray(F32);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    static SkyState skyAt(MemorySegment settings, CelestialState celestial) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocate(CelestialState.BYTES, 8);
            celestial.writeTo(in);
            MemorySegment out = arena.allocate(SkyState.BYTES, 4);
            check((int) SKY_AT.invokeExact(settings, in, out), "matm_sky_at");
            return SkyState.readFrom(out);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    static SkyState skyVeiled(SkyState sky, SkyVeil veil) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment state = arena.allocate(SkyState.BYTES, 4);
            sky.writeTo(state);
            MemorySegment in = arena.allocate(SkyVeil.BYTES, 4);
            veil.writeTo(in);
            check((int) SKY_VEILED.invokeExact(state, in, state), "matm_sky_veiled");
            return SkyState.readFrom(state);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    static float seaHorizon(float eyeAboveSea, float reach) {
        requireAvailable();
        try {
            return (float) SEA_HORIZON.invokeExact(eyeAboveSea, reach);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    static float sunsetWeight(float coverage, Vector3fc dir, Vector3fc sunDirection) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            return (float) SUNSET_WEIGHT.invokeExact(coverage,
                arena.allocateFrom(F32, dir.x(), dir.y(), dir.z()),
                arena.allocateFrom(F32, sunDirection.x(), sunDirection.y(), sunDirection.z()));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The engine's fog settings with no fog in them ({@code matm_fog_settings_default}). Needs no GL context. */
    public static FogSettings fogDefaults() {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(FogSettings.BYTES, 4);
            check((int) FOG_DEFAULTS.invokeExact(out), "matm_fog_settings_default");
            return FogSettings.readFrom(out);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The {@code MasonFog} uniform block for a frame ({@code matm_fog_block}): {@link #FOG_BLOCK_FLOATS} floats, as
     * {@code /shaders/atmosphere/fog.glsl} declares them. Needs no GL context.
     *
     * @param map where the ground fog lies; null = none
     * @throws IllegalArgumentException when a value is outside its range
     */
    public static float[] fogBlock(FogSettings settings, FogFrame frame, FogMap map) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(FogSettings.BYTES, 4);
            settings.writeTo(s);
            MemorySegment f = arena.allocate(FogFrame.BYTES, 8);
            frame.writeTo(f);
            MemorySegment out = arena.allocate(F32, FOG_BLOCK_FLOATS);
            check((int) FOG_BLOCK.invokeExact(s, f, FogMap.pointer(map), out), "matm_fog_block");
            return out.toArray(F32);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * What the fog does to a surface at the eye + (x, y, z) in render space ({@code matm_fog_eval}), exactly as
     * the shader does: shown = surface x transmittance + light, in the space the frame mixes in. Without the ground
     * fog ({@link #fogGroundEval}). Needs no GL context.
     *
     * @return four values: the transmittance, then the light the air adds (r, g, b)
     */
    public static float[] fogEval(FogSettings settings, FogFrame frame, float x, float y, float z) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(FogSettings.BYTES, 4);
            settings.writeTo(s);
            MemorySegment f = arena.allocate(FogFrame.BYTES, 8);
            frame.writeTo(f);
            MemorySegment to = arena.allocateFrom(F32, x, y, z);
            MemorySegment out = arena.allocate(F32, 4);
            check((int) FOG_EVAL.invokeExact(s, f, to, out, out.asSlice(4)), "matm_fog_eval");
            return out.toArray(F32);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * What the ground fog does to a surface {@code dist} blocks from the eye along the unit direction (x, y, z)
     * ({@code matm_fog_ground_eval}), exactly as the shader does: shown = surface x transmittance + light, in the
     * scene's working space. Needs no GL context.
     *
     * @return four values: the transmittance, then the light the fog adds (r, g, b)
     */
    public static float[] fogGroundEval(FogSettings settings, FogFrame frame, FogMap map, float x, float y, float z,
                                        float dist) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(FogSettings.BYTES, 4);
            settings.writeTo(s);
            MemorySegment f = arena.allocate(FogFrame.BYTES, 8);
            frame.writeTo(f);
            MemorySegment dir = arena.allocateFrom(F32, x, y, z);
            MemorySegment out = arena.allocate(F32, 4);
            check((int) FOG_GROUND_EVAL.invokeExact(s, f, FogMap.pointer(map), dir, dist, out, out.asSlice(4)),
                "matm_fog_ground_eval");
            return out.toArray(F32);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The height layers' optical depth along the eye -> eye + (x, y, z) ({@code matm_fog_layer_depth}). */
    public static float fogLayerDepth(FogSettings settings, FogFrame frame, float x, float y, float z) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(FogSettings.BYTES, 4);
            settings.writeTo(s);
            MemorySegment f = arena.allocate(FogFrame.BYTES, 8);
            frame.writeTo(f);
            float depth = (float) FOG_LAYER_DEPTH.invokeExact(s, f, arena.allocateFrom(F32, x, y, z));
            if (depth < 0f) throw new IllegalArgumentException(lastError());
            return depth;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Creates the fog's uniform buffer on uniform-buffer binding point {@code binding} ({@code matm_fog_create});
     * its contents are "no fog" until the first {@link Fog#update}. Needs the GL context current.
     *
     * @param binding 0..35; 0 serves every program even without {@link Fog#attach}
     * @throws IllegalStateException when the library is unavailable or the buffer cannot be created
     */
    public static Fog createFog(int binding) {
        requireAvailable();
        CendaRender.requireGl();
        try {
            MemorySegment ptr = (MemorySegment) FOG_CREATE.invokeExact(binding);
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("matm_fog_create: " + lastError());
            return new Fog(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The fog ({@code matm_fog}): the one uniform buffer behind the {@code MasonFog} block of
     * {@code /shaders/atmosphere/fog.glsl}. {@link #update} writes a frame's values once; every program that
     * includes the file reads them, so no fog uniform is set per program.
     */
    public static final class Fog implements AutoCloseable {

        /** {@code MATM_FOG_MAP_UNIT}: the texture unit reserved for the ground fog's map. */
        public static final int MAP_UNIT = 24;

        private MemorySegment ptr;
        private final Arena arena = Arena.ofConfined();
        private final MemorySegment frameStruct = arena.allocate(FogFrame.BYTES, 8);
        private final MemorySegment settingsStruct = arena.allocate(FogSettings.BYTES, 4);

        private Fog(MemorySegment ptr) {
            this.ptr = ptr;
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("fog closed");
            return ptr;
        }

        /** Replaces the look. @throws IllegalArgumentException when a value is out of range */
        public void settings(FogSettings settings) {
            settings.writeTo(settingsStruct);
            try {
                check((int) FOG_SET_SETTINGS.invokeExact(live(), settingsStruct), "matm_fog_set_settings");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** A copy of the current look. */
        public FogSettings settings() {
            try {
                check((int) FOG_GET_SETTINGS.invokeExact(live(), settingsStruct), "matm_fog_get_settings");
                return FogSettings.readFrom(settingsStruct);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** {@link #update(FogFrame, FogMap)} without ground fog. */
        public void update(FogFrame frame) {
            update(frame, null);
        }

        /**
         * Uploads this frame's block (nothing when it is unchanged) and re-binds the buffer to its binding point; with
         * ground fog this frame, also the cells that are new to {@code map}, whose texture stays on unit
         * {@link #MAP_UNIT}.
         *
         * @param map where the ground fog lies; null = none
         */
        public void update(FogFrame frame, FogMap map) {
            frame.writeTo(frameStruct);
            try {
                check((int) FOG_UPDATE.invokeExact(live(), frameStruct, FogMap.pointer(map)), "matm_fog_update");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * Points a linked program's {@code MasonFog} block at this buffer and its ground-fog sampler at
         * {@link #MAP_UNIT}: once per program, and required for one that fogs surfaces.
         */
        public void attach(int program) {
            try {
                check((int) FOG_ATTACH.invokeExact(live(), program), "matm_fog_attach");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** The buffer's GL name. */
        public int buffer() {
            try {
                return (int) FOG_BUFFER.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Buffer uploads since creation (an unchanged frame uploads nothing). */
        public long uploads() {
            try {
                return (long) FOG_UPLOADS.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Deletes the buffer; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                FOG_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }
}
