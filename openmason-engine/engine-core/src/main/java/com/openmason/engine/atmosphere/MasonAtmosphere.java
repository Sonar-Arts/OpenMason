package com.openmason.engine.atmosphere;

import com.openmason.engine.abi.AtmosphereAbi;
import com.openmason.engine.rendering.CendaRender;
import org.joml.Vector3fc;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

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

    /** {@code MATM_ERR_ARG}, {@code MATM_ERR_RANGE}: the caller's value was refused. */
    private static final int ERR_ARG = AtmosphereAbi.MATM_ERR_ARG, ERR_RANGE = AtmosphereAbi.MATM_ERR_RANGE;
    /** {@code MATM_FOG_BLOCK_FLOATS}. */
    public static final int FOG_BLOCK_FLOATS = AtmosphereAbi.MATM_FOG_BLOCK_FLOATS;

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE = AtmosphereAbi.API.failure();

    private MasonAtmosphere() {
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
            MemorySegment text = AtmosphereAbi.matm_last_error();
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
            check(AtmosphereAbi.matm_celestial_settings_default(out), "matm_celestial_settings_default");
            return CelestialSettings.readFrom(out);
        }
    }

    /** @throws IllegalArgumentException naming the first field of {@code settings} outside its range */
    static void checkCelestial(MemorySegment settings) {
        requireAvailable();
        check(AtmosphereAbi.matm_celestial_settings_check(settings), "matm_celestial_settings_check");
    }

    /** The angle from sun to moon at {@code phase}, radians: 2 pi x phase. */
    public static float moonElongation(float phase) {
        requireAvailable();
        return AtmosphereAbi.matm_moon_elongation(phase);
    }

    /** The share of the moon's disc that is sunlit at {@code phase}, 0 (new) to 1 (full). */
    public static float moonIlluminated(float phase) {
        requireAvailable();
        return AtmosphereAbi.matm_moon_illuminated(phase);
    }

    /** The moon's light at {@code phase} relative to a full moon (1): the observed lunar phase curve. */
    public static float moonBrightness(float phase) {
        requireAvailable();
        return AtmosphereAbi.matm_moon_brightness(phase);
    }

    static float[] trackEval(MemorySegment track, float x, Arena arena) {
        requireAvailable();
        MemorySegment out = arena.allocate(F32, 3);
        check(AtmosphereAbi.matm_track_eval(track, x, out), "matm_track_eval");
        return out.toArray(F32);
    }

    static SkyState skyAt(MemorySegment settings, CelestialState celestial) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocate(CelestialState.BYTES, 8);
            celestial.writeTo(in);
            MemorySegment out = arena.allocate(SkyState.BYTES, 4);
            check(AtmosphereAbi.matm_sky_at(settings, in, out), "matm_sky_at");
            return SkyState.readFrom(out);
        }
    }

    static SkyState skyVeiled(SkyState sky, SkyVeil veil) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment state = arena.allocate(SkyState.BYTES, 4);
            sky.writeTo(state);
            MemorySegment in = arena.allocate(SkyVeil.BYTES, 4);
            veil.writeTo(in);
            check(AtmosphereAbi.matm_sky_veiled(state, in, state), "matm_sky_veiled");
            return SkyState.readFrom(state);
        }
    }

    static float seaHorizon(float eyeAboveSea, float reach) {
        requireAvailable();
        return AtmosphereAbi.matm_sea_horizon(eyeAboveSea, reach);
    }

    static float sunsetWeight(float coverage, Vector3fc dir, Vector3fc sunDirection) {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            return AtmosphereAbi.matm_sunset_weight(coverage,
                arena.allocateFrom(F32, dir.x(), dir.y(), dir.z()),
                arena.allocateFrom(F32, sunDirection.x(), sunDirection.y(), sunDirection.z()));
        }
    }

    /** The engine's fog settings with no fog in them ({@code matm_fog_settings_default}). Needs no GL context. */
    public static FogSettings fogDefaults() {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(FogSettings.BYTES, 4);
            check(AtmosphereAbi.matm_fog_settings_default(out), "matm_fog_settings_default");
            return FogSettings.readFrom(out);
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
            check(AtmosphereAbi.matm_fog_block(s, f, FogMap.pointer(map), out), "matm_fog_block");
            return out.toArray(F32);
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
            check(AtmosphereAbi.matm_fog_eval(s, f, to, out, out.asSlice(4)), "matm_fog_eval");
            return out.toArray(F32);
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
            check(AtmosphereAbi.matm_fog_ground_eval(s, f, FogMap.pointer(map), dir, dist, out, out.asSlice(4)),
                "matm_fog_ground_eval");
            return out.toArray(F32);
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
            float depth = AtmosphereAbi.matm_fog_layer_depth(s, f, arena.allocateFrom(F32, x, y, z));
            if (depth < 0f) throw new IllegalArgumentException(lastError());
            return depth;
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
        MemorySegment ptr = AtmosphereAbi.matm_fog_create(binding);
        if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("matm_fog_create: " + lastError());
        return new Fog(ptr);
    }

    /**
     * The fog ({@code matm_fog}): the one uniform buffer behind the {@code MasonFog} block of
     * {@code /shaders/atmosphere/fog.glsl}. {@link #update} writes a frame's values once; every program that
     * includes the file reads them, so no fog uniform is set per program.
     */
    public static final class Fog implements AutoCloseable {

        /** {@code MATM_FOG_MAP_UNIT}: the texture unit reserved for the ground fog's map. */
        public static final int MAP_UNIT = AtmosphereAbi.MATM_FOG_MAP_UNIT;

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
            check(AtmosphereAbi.matm_fog_set_settings(live(), settingsStruct), "matm_fog_set_settings");
        }

        /** A copy of the current look. */
        public FogSettings settings() {
            check(AtmosphereAbi.matm_fog_get_settings(live(), settingsStruct), "matm_fog_get_settings");
            return FogSettings.readFrom(settingsStruct);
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
            check(AtmosphereAbi.matm_fog_update(live(), frameStruct, FogMap.pointer(map)), "matm_fog_update");
        }

        /**
         * Points a linked program's {@code MasonFog} block at this buffer and its ground-fog sampler at
         * {@link #MAP_UNIT}: once per program, and required for one that fogs surfaces.
         */
        public void attach(int program) {
            check(AtmosphereAbi.matm_fog_attach(live(), program), "matm_fog_attach");
        }

        /** The buffer's GL name. */
        public int buffer() {
            return AtmosphereAbi.matm_fog_buffer(live());
        }

        /** Buffer uploads since creation (an unchanged frame uploads nothing). */
        public long uploads() {
            return AtmosphereAbi.matm_fog_uploads(live());
        }

        /** Deletes the buffer; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                AtmosphereAbi.matm_fog_destroy(ptr);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }
}
