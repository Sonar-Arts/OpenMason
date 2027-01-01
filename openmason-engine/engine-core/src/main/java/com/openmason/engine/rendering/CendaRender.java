package com.openmason.engine.rendering;

import com.openmason.engine.abi.RenderAbi;
import com.openmason.engine.abi.RenderAbi.cx_post_ao_frame;
import com.openmason.engine.abi.RenderAbi.cx_post_frame;
import com.openmason.engine.abi.RenderAbi.cx_volume_sources;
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

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM binding to Cenda's native render passes ({@code cx_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/render.h}): the final
 * tone-map pass, the water pass (#124), the volumetrics pass (#112) and the post stack (#127). The passes, their GL objects and their GL state handling are native; this class only resolves
 * the shader sources (engine-core resources), loads GL
 * into the library once (an upcall over LWJGL's GL function provider, i.e. the context the host created) and owns
 * the handles' lifetime.
 *
 * <p>No Java fallback: when the library is missing or fails the {@code cx_abi_version} handshake,
 * {@link #isAvailable()} is false, {@link #unavailableReason()} says why, and creating a pass throws.
 * Everything here runs on the thread whose GL context is current.</p>
 */
public final class CendaRender {

    private static final String FULLSCREEN_VERT = "/shaders/postfx/fullscreen.vert";
    private static final String TONEMAP_FRAG = "/shaders/postfx/tonemap.frag";
    private static final String UNDERWATER_FRAG = "/shaders/water/underwater.frag";

    /** The shaders of {@code cx_post_sources}, in its order. */
    public static final String[] POST_SHADERS = {FULLSCREEN_VERT, TONEMAP_FRAG, "/shaders/postfx/bloom_down.frag",
        "/shaders/postfx/bloom_up.frag", "/shaders/postfx/ao.frag", "/shaders/postfx/ao_blur.frag",
        "/shaders/postfx/ao_apply.frag", "/shaders/postfx/fxaa.frag", "/shaders/postfx/smaa_edge.vert",
        "/shaders/postfx/smaa_edge.frag", "/shaders/postfx/smaa_weight.vert", "/shaders/postfx/smaa_weight.frag",
        "/shaders/postfx/smaa_blend.vert", "/shaders/postfx/smaa_blend.frag", "/shaders/postfx/taa.frag"};

    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE = RenderAbi.API.failure();

    private CendaRender() {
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
            MemorySegment text = RenderAbi.cx_last_error();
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
            if (RenderAbi.cx_gl_loaded() != 0 && !stale) return;
            MemorySegment getProc = RenderAbi.cx_gl_get_proc.pointer(name -> procAddress(provider, name), arena);
            check(RenderAbi.cx_gl_load(getProc), "cx_gl_load");
            computeLoaded = GL.getCapabilities().OpenGL43;
            if (GlStateGuard.ENABLED) GlStateGuard.enable(true);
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
     * Creates the final tone-map pass ({@code postfx/tonemap.frag}). Needs the GL context current.
     *
     * @throws IllegalStateException when the library is unavailable or the pass fails to build
     */
    public static ToneMap createToneMap() {
        ensureGl();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment ptr = RenderAbi.cx_tonemap_create(
                source(arena, FULLSCREEN_VERT), source(arena, TONEMAP_FRAG));
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_tonemap_create: " + lastError());
            return new ToneMap(ptr);
        }
    }

    private static MemorySegment source(Arena arena, String path) {
        return arena.allocateFrom(ShaderResourceLoader.load(path));
    }

    /** The engine's shaders at {@code paths} and {@code more}, as the array of pointers a native struct of sources is. */
    public static MemorySegment shaders(Arena arena, String[] paths, String... more) {
        MemorySegment out = arena.allocate((paths.length + more.length) * 8L, 8);
        for (int i = 0; i < paths.length; i++) out.set(ValueLayout.ADDRESS, i * 8L, source(arena, paths[i]));
        for (int i = 0; i < more.length; i++) {
            out.set(ValueLayout.ADDRESS, (paths.length + i) * 8L, source(arena, more[i]));
        }
        return out;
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
            check(RenderAbi.cx_tonemap_draw(ptr, sceneTexture, exposure, nightAdaptation), "cx_tonemap_draw");
        }

        /** Deletes the pass; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                RenderAbi.cx_tonemap_destroy(ptr);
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
            check(RenderAbi.cx_water_settings_default(out), "cx_water_settings_default");
            return WaterSettings.readFrom(out);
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
            check(RenderAbi.cx_water_wave_phases(in, originX, originZ, out), "cx_water_wave_phases");
            return out.toArray(F32);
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
            return RenderAbi.cx_water_wave_height(in, x, z, time);
        }
    }

    /**
     * Creates the water pass with the default settings. Needs the GL context current.
     *
     * @throws IllegalStateException when the library is unavailable
     */
    public static Water createWater() {
        ensureGl();
        MemorySegment ptr = RenderAbi.cx_water_create();
        if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_water_create: " + lastError());
        return new Water(ptr);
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
     * The program is the host's: {@link com.openmason.engine.rendering.water.WaterShaderSource#fragment}
     * linked with the vertex stage of its water meshes. Between {@code begin} and {@code end} it is current, so the host may set its hooks' uniforms.
     */
    public static final class Water implements AutoCloseable {

        /** {@code CX_WATER_STAGE_DEPTH}. */
        public static final int STAGE_DEPTH = RenderAbi.CX_WATER_STAGE_DEPTH;
        /** {@code CX_WATER_STAGE_COLOR}. */
        public static final int STAGE_COLOR = RenderAbi.CX_WATER_STAGE_COLOR;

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
            check(RenderAbi.cx_water_set_settings(live(), settingsStruct), "cx_water_set_settings");
        }

        /** A copy of the current look. */
        public WaterSettings settings() {
            check(RenderAbi.cx_water_get_settings(live(), settingsStruct), "cx_water_get_settings");
            return WaterSettings.readFrom(settingsStruct);
        }

        /**
         * The host's own copies of the scene's depth and colour (GL texture names of the viewport's size, such as
         * the frame graph's {@code Pass.sceneDepth()} / {@code sceneColor()}), used from the next {@link #begin} instead of copies the pass
         * takes itself. Set them every frame; {@code (0, 0)} returns to the pass's own.
         */
        public void scene(int depthTexture, int colorTexture) {
            check(RenderAbi.cx_water_set_scene(live(), depthTexture, colorTexture), "cx_water_set_scene");
        }

        /**
         * Starts the pass in the depth stage: copies the bound draw framebuffer's colour and depth, binds the
         * copies on the frame's two units, makes {@code programId} current and sets the pass's uniforms on it.
         */
        public void begin(int programId, WaterFrame frame) {
            frame.writeTo(frameStruct);
            check(RenderAbi.cx_water_begin(live(), programId, frameStruct), "cx_water_begin");
        }

        /** Switches to the colour stage (after the depth round of draws). */
        public void colorStage() {
            stage(STAGE_COLOR);
        }

        /** Switches the stage: {@link #STAGE_DEPTH} or {@link #STAGE_COLOR}. */
        public void stage(int stage) {
            check(RenderAbi.cx_water_stage(live(), stage), "cx_water_stage");
        }

        /** Sets the LOD dissolve of the draws that follow: 1 = solid. */
        public void fade(float fade) {
            check(RenderAbi.cx_water_fade(live(), fade), "cx_water_fade");
        }

        /** Ends the pass and restores the GL state {@link #begin} changed. */
        public void end() {
            check(RenderAbi.cx_water_end(live()), "cx_water_end");
        }

        /** The scene copies' GL textures: depth, colour (0 before the first {@link #begin}). */
        public int[] textures() {
            try (Arena scratch = Arena.ofConfined()) {
                MemorySegment out = scratch.allocate(I32, 2);
                check(RenderAbi.cx_water_textures(live(), out), "cx_water_textures");
                return out.toArray(I32);
            }
        }

        /** Deletes the pass's scene copies; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                RenderAbi.cx_water_destroy(ptr);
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
            check(RenderAbi.cx_underwater_settings_default(out), "cx_underwater_settings_default");
            return UnderwaterSettings.readFrom(out);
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
            check(RenderAbi.cx_underwater_fog(in, eyeDepth, dirY, distance, out, out.asSlice(12)), "cx_underwater_fog");
            return out.toArray(F32);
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
            MemorySegment ptr = RenderAbi.cx_underwater_create(
                source(arena, FULLSCREEN_VERT), source(arena, UNDERWATER_FRAG));
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_underwater_create: " + lastError());
            return new Underwater(ptr);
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
            check(RenderAbi.cx_underwater_set_settings(live(), settingsStruct), "cx_underwater_set_settings");
        }

        /** A copy of the current look. */
        public UnderwaterSettings settings() {
            check(RenderAbi.cx_underwater_get_settings(live(), settingsStruct), "cx_underwater_get_settings");
            return UnderwaterSettings.readFrom(settingsStruct);
        }

        /**
         * The host's own copies of the scene's depth and colour (GL texture names of the viewport's size, such as
         * the frame graph's {@code Pass.sceneDepth()} / {@code sceneColor()}), used by the draws that follow instead of copies the pass
         * takes itself. Set them every frame; {@code (0, 0)} returns to the pass's own.
         */
        public void scene(int depthTexture, int colorTexture) {
            check(RenderAbi.cx_underwater_set_scene(live(), depthTexture, colorTexture), "cx_underwater_set_scene");
        }

        /**
         * Copies the bound draw framebuffer's colour and depth and redraws the colour through the pass. Restores
         * the GL state it changes; depth is not written.
         */
        public void draw(UnderwaterFrame frame) {
            frame.writeTo(frameStruct);
            check(RenderAbi.cx_underwater_draw(live(), frameStruct), "cx_underwater_draw");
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
            check(RenderAbi.cx_underwater_draw_with(live(), program, frameStruct), "cx_underwater_draw_with");
        }

        /** Deletes the pass; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                RenderAbi.cx_underwater_destroy(ptr);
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
            check(RenderAbi.cx_volume_settings_default(out), "cx_volume_settings_default");
            return VolumeSettings.readFrom(out);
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
            check(RenderAbi.cx_post_defaults(out), "cx_post_defaults");
            return PostFxSettings.readFrom(out);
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
            MemorySegment ptr = RenderAbi.cx_post_create(shaders(arena, POST_SHADERS));
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_post_create: " + lastError());
            return new Post(ptr, true);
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
            cx_volume_sources.set_fullscreen_vert(struct, source(arena, VolumeSources.VERTEX));
            cx_volume_sources.set_march_frag(struct, source(arena, VolumeSources.MARCH));
            cx_volume_sources.set_light_frag(struct, source(arena, VolumeSources.LIGHT_BAKE));
            cx_volume_sources.set_temporal_frag(struct, source(arena, VolumeSources.TEMPORAL));
            cx_volume_sources.set_composite_frag(struct, source(arena, VolumeSources.COMPOSITE));
            cx_volume_sources.set_module(struct, arena.allocateFrom(sources.module()));
            cx_volume_sources.set_entry_module(struct, arena.allocateFrom(sources.entryModule()));
            int variants = sources.variantDefines().size();
            cx_volume_sources.set_variant_count(struct, variants);
            for (int i = 0; i < VolumeSources.MAX_VARIANTS; i++) {
                cx_volume_sources.set_variant_defines(struct, i, i < variants
                    ? arena.allocateFrom(sources.variantDefines().get(i)) : MemorySegment.NULL);
            }
            cx_volume_sources.set_light_defines(struct, arena.allocateFrom(sources.lightDefines()));
            MemorySegment ptr = RenderAbi.cx_volume_create(struct);
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("cx_volume_create: " + lastError());
            return new Volume(ptr, variants);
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
            check(RenderAbi.cx_volume_set_settings(live(), settingsStruct), "cx_volume_set_settings");
        }

        /** A copy of the current settings. */
        public VolumeSettings settings() {
            check(RenderAbi.cx_volume_get_settings(live(), settingsStruct), "cx_volume_get_settings");
            return VolumeSettings.readFrom(settingsStruct);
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
            int n = RenderAbi.cx_volume_programs(live(), names, 8);
            if (n < 0) throw new IllegalStateException("cx_volume_programs: " + lastError());
            return names.asSlice(0, n * 4L).toArray(I32);
        }

        /**
         * The host's own copy of the scene's depth (a GL texture name of the viewport's size, such as the frame
         * graph's {@code Pass.sceneDepth()}), used by the renders that follow instead of a copy the pass takes
         * itself. Set it every frame; 0 returns to the pass's own.
         */
        public void scene(int depthTexture) {
            check(RenderAbi.cx_volume_set_scene(live(), depthTexture), "cx_volume_set_scene");
        }

        /** Runs the stages {@code frame.flags} ask for ({@code cx_volume_render}). */
        public void render(VolumeFrame frame) {
            frame.writeTo(frameStruct);
            check(RenderAbi.cx_volume_render(live(), frameStruct), "cx_volume_render");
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
            check(RenderAbi.cx_volume_light_bind(live(), program, firstUnit, lightOrigin), "cx_volume_light_bind");
        }

        /**
         * GL texture names: [0] the accumulated buffer drawn this frame (rgb premultiplied light, a
         * transmittance; 0 when nothing was drawn), [1] each pixel's distance to its medium in the red channel
         * (negative where none), [2] and [3] the light volume's cascades.
         */
        public int[] textures() {
            check(RenderAbi.cx_volume_textures(live(), names), "cx_volume_textures");
            return names.asSlice(0, 16).toArray(I32);
        }

        /** Bytes of GPU memory the pass's textures hold now. */
        public long gpuBytes() {
            return RenderAbi.cx_volume_gpu_bytes(live());
        }

        /** Light-volume layers the last {@link #render} baked. */
        public int lastBake() {
            return RenderAbi.cx_volume_last_bake(live());
        }

        /** Turns the pass's own GPU stage timing on or off ({@code cx_volume_profile}; off by default). */
        public void profile(boolean enable) {
            check(RenderAbi.cx_volume_profile(live(), enable ? 1 : 0), "cx_volume_profile");
        }

        /**
         * The newest stage times that have come back, milliseconds of GPU time: the light bake, the depth copy
         * and march, the temporal stage, the composite. Zeros until a profiled frame has come back.
         */
        public float[] timings() {
            check(RenderAbi.cx_volume_timings(live(), names), "cx_volume_timings");
            return names.asSlice(0, 16).toArray(F32);
        }

        /** Deletes the pass's programs and textures; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                RenderAbi.cx_volume_destroy(ptr);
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

        /** False for the stack of a post chain, which deletes it. */
        private final boolean owned;

        private Post(MemorySegment ptr, boolean owned) {
            this.ptr = ptr;
            this.owned = owned;
        }

        /** The stack at {@code ptr}, whose owner deletes it. */
        public static Post of(MemorySegment ptr) {
            return new Post(ptr, false);
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("post stack closed");
            return ptr;
        }

        /** Replaces the settings (the native side clamps them). */
        public void settings(PostFxSettings settings) {
            settings.writeTo(settingsStruct);
            check(RenderAbi.cx_post_set_settings(live(), settingsStruct), "cx_post_set_settings");
        }

        /** A copy of the current (clamped) settings. */
        public PostFxSettings settings() {
            check(RenderAbi.cx_post_get_settings(live(), settingsStruct), "cx_post_get_settings");
            return PostFxSettings.readFrom(settingsStruct);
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
                check(RenderAbi.cx_post_set_lut(live(), data, rgba == null ? 0 : size), "cx_post_set_lut");
            }
        }

        /** Gives the host's scene framebuffer the ambient capture attachment (after creating or resizing it). */
        public void ambientAttach(int fbo, int width, int height) {
            check(RenderAbi.cx_post_ambient_attach(live(), fbo, width, height), "cx_post_ambient_attach");
        }

        /** Starts a frame (clears the capture when AO is on), after the host cleared its scene target. */
        public void beginFrame(int fbo) {
            check(RenderAbi.cx_post_begin_frame(live(), fbo), "cx_post_begin_frame");
        }

        /** Turns the ambient capture on or off for {@code fbo}. */
        public void ambientCapture(int fbo, boolean on) {
            check(RenderAbi.cx_post_ambient_capture(live(), fbo, on ? 1 : 0), "cx_post_ambient_capture");
        }

        /**
         * Occludes the captured ambient light in the scene colour ({@code cx_post_ambient_occlusion}); restores
         * every GL state it touches.
         *
         * @param projection the column-major perspective projection the scene was drawn with (16 floats)
         */
        public void ambientOcclusion(int sceneColor, int sceneDepth, int width, int height, float[] projection,
                                     int frameIndex) {
            cx_post_ao_frame.set_scene_color(aoFrame, sceneColor);
            cx_post_ao_frame.set_scene_depth(aoFrame, sceneDepth);
            cx_post_ao_frame.set_width(aoFrame, width);
            cx_post_ao_frame.set_height(aoFrame, height);
            for (int i = 0; i < 16; i++) cx_post_ao_frame.set_projection(aoFrame, i, projection[i]);
            cx_post_ao_frame.set_frame_index(aoFrame, frameIndex);
            check(RenderAbi.cx_post_ambient_occlusion(live(), aoFrame), "cx_post_ambient_occlusion");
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
            cx_post_frame.set_scene_color(frame, sceneColor);
            cx_post_frame.set_width(frame, width);
            cx_post_frame.set_height(frame, height);
            cx_post_frame.set_exposure(frame, exposure);
            cx_post_frame.set_night_adaptation(frame, nightAdaptation);
            cx_post_frame.set_scene_depth(frame, sceneDepth);
            for (int i = 0; i < 16; i++) {
                cx_post_frame.set_reprojection(frame, i, reprojection != null ? reprojection[i] : (i % 5 == 0 ? 1f : 0f));
                cx_post_frame.set_projection(frame, i, projection != null ? projection[i] : 0f);
            }
            cx_post_frame.set_reset(frame, reset ? 1 : 0);
            check(RenderAbi.cx_post_finish(live(), frame), "cx_post_finish");
        }

        /**
         * TAA's sub-pixel offset in NDC for the next frame at {@code width} x {@code height} ({@code cx_post_jitter}):
         * draw the scene with {@code translate(x, y, 0) x projection}. (0, 0) while TAA is off.
         */
        public void jitter(int width, int height, float[] out) {
            check(RenderAbi.cx_post_jitter(live(), width, height, jitterOut), "cx_post_jitter");
            out[0] = jitterOut.get(F32, 0);
            out[1] = jitterOut.get(F32, 4);
        }

        /** A GL texture of the stack's ({@code TEXTURE_*}), 0 if none. */
        public int texture(int which) {
            return RenderAbi.cx_post_texture(live(), which);
        }

        /** Deletes the stack's programs and textures; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                if (owned) RenderAbi.cx_post_destroy(ptr);
            } finally {
                ptr = null;
                arena.close();
            }
        }
    }
}
