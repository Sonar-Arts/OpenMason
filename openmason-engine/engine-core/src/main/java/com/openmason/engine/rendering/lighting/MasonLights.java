package com.openmason.engine.rendering.lighting;

import com.openmason.engine.cenda.CendaKernels;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.shadow.ShadowCascade;
import com.openmason.engine.rendering.shadow.ShadowSettings;
import org.joml.Matrix4fc;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemoryLayout.PathElement;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.StructLayout;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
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

    private static final Logger LOGGER = LoggerFactory.getLogger(MasonLights.class);

    /** Must equal {@code MLT_ABI_VERSION} in lights.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 4;

    /** {@code MLT_OK} and the {@code MLT_ERR_*} codes. */
    static final int OK = 0, ERR_ARG = -1, ERR_STATE = -2, ERR_GL = -3, ERR_ALLOC = -4;

    /** {@code MLT_MAX_NEAR}: near (shadowed, bounce-lit) light slots. */
    public static final int MAX_NEAR = 16;
    /** {@code MLT_MAX_FAR}: far (unshadowed) light slots. */
    public static final int MAX_FAR = 1008;
    /** {@code MLT_FAR_GRID_X/Y/Z}: the far lights' lookup grid, in cells. */
    public static final int FAR_GRID_X = 16, FAR_GRID_Y = 4, FAR_GRID_Z = 16;
    /** {@code MLT_FAR_GRID_CELLS}. */
    public static final int FAR_GRID_CELLS = FAR_GRID_X * FAR_GRID_Y * FAR_GRID_Z;
    /** {@code MLT_SHADOW_FACES}: depth views per point light. */
    public static final int SHADOW_FACES = 6;
    /** {@code MLT_INDIRECT_SIZE}: cells per bounce-volume edge; the light sits in cell 11. */
    public static final int INDIRECT_SIZE = 23;
    /** {@code MLT_INDIRECT_GRID}: volumes tiled GRID x GRID in the atlas. */
    public static final int INDIRECT_GRID = 4;
    /** Cells of one bounce volume (INDIRECT_SIZE cubed). */
    public static final int INDIRECT_CELLS = INDIRECT_SIZE * INDIRECT_SIZE * INDIRECT_SIZE;
    /** {@code MLT_MAX_CASCADES}: sun cascades the schedule handles. */
    public static final int MAX_CASCADES = 4;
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
    public static final int CANDIDATE_LOCAL = 1;
    /** {@code MLT_CELL_OPEN}: light passes. */
    public static final byte CELL_OPEN = 0;
    /** {@code MLT_CELL_SOLID}: blocks light and reflects it. */
    public static final byte CELL_SOLID = 1;
    /** {@code MLT_CELL_UNKNOWN}: blocks light, reflects none (unloaded space). */
    public static final byte CELL_UNKNOWN = 2;
    /** {@code MLT_INDIRECT_REFLECTANCE}, {@code MLT_INDIRECT_STEP_TRANSMISSION}, {@code MLT_INDIRECT_SPREAD_STEPS}. */
    public static final float INDIRECT_REFLECTANCE = 0.22f, INDIRECT_STEP_TRANSMISSION = 0.55f;
    public static final int INDIRECT_SPREAD_STEPS = 4;

    /** Selection entries one {@link Selector#select} can write (near_limit + far_capacity never exceeds this). */
    private static final int SELECTION_CAPACITY = MAX_NEAR + MAX_FAR;

    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    private static final ValueLayout.OfByte U8 = ValueLayout.JAVA_BYTE;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    // ---- Struct layouts (natural C alignment; x86-64 / aarch64 SysV and Win64 agree). The member names are the C
    // ---- ones: MasonLightsLayoutTest recomputes every offset from lights.h and compares. FFM refuses a misaligned
    // ---- member, so a wrong layout fails class initialisation instead of corrupting memory.

    /** mlt_select_settings, 16 bytes: near_capacity @0, far_capacity @4, local_reach @8, reserved @12. */
    static final StructLayout SELECT_SETTINGS = MemoryLayout.structLayout(
        I32.withName("near_capacity"), I32.withName("far_capacity"), F32.withName("local_reach"),
        I32.withName("reserved")).withName("mlt_select_settings");

    /** mlt_candidate, 56 bytes: position double[3] @0, tie int64[3] @24, tie_class @48, flags @52. */
    static final StructLayout CANDIDATE = MemoryLayout.structLayout(
        MemoryLayout.sequenceLayout(3, F64).withName("position"), MemoryLayout.sequenceLayout(3, I64).withName("tie"),
        I32.withName("tie_class"), I32.withName("flags")).withName("mlt_candidate");

    /** mlt_selection, 16 bytes: candidate @0, near @4, distance_sq @8, reserved @12. */
    static final StructLayout SELECTION = MemoryLayout.structLayout(
        I32.withName("candidate"), I32.withName("near"), F32.withName("distance_sq"),
        I32.withName("reserved")).withName("mlt_selection");

    /**
     * mlt_light, 56 bytes: position double[3] @0, color float[3] @24, peak @36, period @40, floor_ @44, elapsed @48,
     * far @52.
     */
    static final StructLayout LIGHT = MemoryLayout.structLayout(
        MemoryLayout.sequenceLayout(3, F64).withName("position"), MemoryLayout.sequenceLayout(3, F32).withName("color"),
        F32.withName("peak"), F32.withName("period"), F32.withName("floor_"), F32.withName("elapsed"),
        I32.withName("far")).withName("mlt_light");

    /** mlt_lights_frame, 40 bytes: origin int64[3] @0, radius @24, soft_cap @28, night_ambient @32, day_ambient @36. */
    static final StructLayout LIGHTS_FRAME = MemoryLayout.structLayout(
        MemoryLayout.sequenceLayout(3, I64).withName("origin"), F32.withName("radius"), F32.withName("soft_cap"),
        F32.withName("night_ambient"), F32.withName("day_ambient")).withName("mlt_lights_frame");

    /** mlt_published, 8 bytes: slot @0, pulse @4. */
    static final StructLayout PUBLISHED = MemoryLayout.structLayout(
        I32.withName("slot"), F32.withName("pulse")).withName("mlt_published");

    /**
     * mlt_pshadow_settings, 32 bytes: capacity @0, resolution @4, radius @8, near_plane @12, cube_edge @16,
     * offset_factor @20, offset_units @24, reserved @28.
     */
    static final StructLayout PSHADOW_SETTINGS = MemoryLayout.structLayout(
        I32.withName("capacity"), I32.withName("resolution"), F32.withName("radius"), F32.withName("near_plane"),
        F32.withName("cube_edge"), F32.withName("offset_factor"), F32.withName("offset_units"),
        I32.withName("reserved")).withName("mlt_pshadow_settings");

    /** mlt_pshadow_cube, 32 bytes: identity uint64 @0, min int64[3] @8. */
    static final StructLayout PSHADOW_CUBE = MemoryLayout.structLayout(
        I64.withName("identity"), MemoryLayout.sequenceLayout(3, I64).withName("min")).withName("mlt_pshadow_cube");

    /** mlt_pshadow_caster, 32 bytes: center double[3] @0, radius @24, reserved @28. */
    static final StructLayout PSHADOW_CASTER = MemoryLayout.structLayout(
        MemoryLayout.sequenceLayout(3, F64).withName("center"), F32.withName("radius"),
        I32.withName("reserved")).withName("mlt_pshadow_caster");

    /**
     * mlt_pshadow_view, 224 bytes (64-bit pointers): view float[16] @0, projection float[16] @64, view_projection
     * float[16] @128, refresh @192, layer @196, cubes pointer @200, cube_count @208, caster_count @212, casters
     * pointer @216.
     */
    static final StructLayout PSHADOW_VIEW = MemoryLayout.structLayout(
        MemoryLayout.sequenceLayout(16, F32).withName("view"), MemoryLayout.sequenceLayout(16, F32).withName("projection"),
        MemoryLayout.sequenceLayout(16, F32).withName("view_projection"), I32.withName("refresh"),
        I32.withName("layer"), ADDR.withName("cubes"), I32.withName("cube_count"), I32.withName("caster_count"),
        ADDR.withName("casters")).withName("mlt_pshadow_view");

    /**
     * mlt_sun_settings, 64 bytes: cascades @0, interval int32[4] @4, phase int32[4] @20, stale_move_fraction @36,
     * stale_move_min @40, stale_turn_dot @44, fade_start @48, fade_range @52, key_jump_dot @56, reserved @60.
     */
    static final StructLayout SUN_SETTINGS = MemoryLayout.structLayout(
        I32.withName("cascades"), MemoryLayout.sequenceLayout(MAX_CASCADES, I32).withName("interval"),
        MemoryLayout.sequenceLayout(MAX_CASCADES, I32).withName("phase"), F32.withName("stale_move_fraction"),
        F32.withName("stale_move_min"), F32.withName("stale_turn_dot"), F32.withName("fade_start"),
        F32.withName("fade_range"), F32.withName("key_jump_dot"), I32.withName("reserved")).withName("mlt_sun_settings");

    /**
     * mlt_sun_frame, 72 bytes: enabled @0, settings_changed @4, key_direction float[3] @8, forward float[3] @20,
     * anchor double[3] @32, radius float[4] @56.
     */
    static final StructLayout SUN_FRAME = MemoryLayout.structLayout(
        I32.withName("enabled"), I32.withName("settings_changed"),
        MemoryLayout.sequenceLayout(3, F32).withName("key_direction"), MemoryLayout.sequenceLayout(3, F32).withName("forward"),
        MemoryLayout.sequenceLayout(3, F64).withName("anchor"),
        MemoryLayout.sequenceLayout(MAX_CASCADES, F32).withName("radius")).withName("mlt_sun_frame");

    /** mlt_sun_plan, 28 bytes: active @0, fade @4, update int32[4] @8, full @24. */
    static final StructLayout SUN_PLAN = MemoryLayout.structLayout(
        I32.withName("active"), F32.withName("fade"), MemoryLayout.sequenceLayout(MAX_CASCADES, I32).withName("update"),
        I32.withName("full")).withName("mlt_sun_plan");
    static final StructLayout SUN_COVER = MemoryLayout.structLayout(
        MemoryLayout.sequenceLayout(16, F32).withName("view"), MemoryLayout.sequenceLayout(16, F32).withName("projection"),
        MemoryLayout.sequenceLayout(3, I64).withName("origin"), MemoryLayout.sequenceLayout(MAX_CASCADES, F32).withName("split_far"),
        F32.withName("near_distance"), F32.withName("caster_backup"), I32.withName("resolution"), I32.withName("reserved"))
        .withName("mlt_sun_cover");
    static final StructLayout CASCADE = MemoryLayout.structLayout(
        MemoryLayout.sequenceLayout(16, F32).withName("light_view_proj"), MemoryLayout.sequenceLayout(3, F32).withName("center"),
        F32.withName("radius"), F32.withName("split_far"), F32.withName("texel"),
        MemoryLayout.sequenceLayout(2, I32).withName("reserved")).withName("mlt_cascade");

    /** Every struct of lights.h, for the layout test. */
    static final List<StructLayout> STRUCTS = List.of(SELECT_SETTINGS, CANDIDATE, SELECTION, LIGHT, LIGHTS_FRAME,
        PUBLISHED, PSHADOW_SETTINGS, PSHADOW_CUBE, PSHADOW_CASTER, PSHADOW_VIEW, SUN_SETTINGS, SUN_FRAME, SUN_PLAN,
        SUN_COVER, CASCADE);

    private static long off(StructLayout layout, String member) {
        return layout.byteOffset(PathElement.groupElement(member));
    }

    private static final long SS_NEAR = off(SELECT_SETTINGS, "near_capacity"), SS_FAR = off(SELECT_SETTINGS, "far_capacity"),
        SS_REACH = off(SELECT_SETTINGS, "local_reach"), SS_RESERVED = off(SELECT_SETTINGS, "reserved");
    private static final long CA_POSITION = off(CANDIDATE, "position"), CA_TIE = off(CANDIDATE, "tie"),
        CA_TIE_CLASS = off(CANDIDATE, "tie_class"), CA_FLAGS = off(CANDIDATE, "flags");
    private static final long SE_CANDIDATE = off(SELECTION, "candidate"), SE_NEAR = off(SELECTION, "near"),
        SE_DISTANCE = off(SELECTION, "distance_sq");
    private static final long LI_POSITION = off(LIGHT, "position"), LI_COLOR = off(LIGHT, "color"),
        LI_PEAK = off(LIGHT, "peak"), LI_PERIOD = off(LIGHT, "period"), LI_FLOOR = off(LIGHT, "floor_"),
        LI_ELAPSED = off(LIGHT, "elapsed"), LI_FAR = off(LIGHT, "far");
    private static final long LF_ORIGIN = off(LIGHTS_FRAME, "origin"), LF_RADIUS = off(LIGHTS_FRAME, "radius"),
        LF_SOFT_CAP = off(LIGHTS_FRAME, "soft_cap"), LF_NIGHT = off(LIGHTS_FRAME, "night_ambient"),
        LF_DAY = off(LIGHTS_FRAME, "day_ambient");
    private static final long PU_SLOT = off(PUBLISHED, "slot"), PU_PULSE = off(PUBLISHED, "pulse");
    private static final long PS_CAPACITY = off(PSHADOW_SETTINGS, "capacity"),
        PS_RESOLUTION = off(PSHADOW_SETTINGS, "resolution"), PS_RADIUS = off(PSHADOW_SETTINGS, "radius"),
        PS_NEAR = off(PSHADOW_SETTINGS, "near_plane"), PS_CUBE_EDGE = off(PSHADOW_SETTINGS, "cube_edge"),
        PS_OFFSET_FACTOR = off(PSHADOW_SETTINGS, "offset_factor"), PS_OFFSET_UNITS = off(PSHADOW_SETTINGS, "offset_units"),
        PS_RESERVED = off(PSHADOW_SETTINGS, "reserved");
    private static final long CU_IDENTITY = off(PSHADOW_CUBE, "identity"), CU_MIN = off(PSHADOW_CUBE, "min");
    private static final long CS_CENTER = off(PSHADOW_CASTER, "center"), CS_RADIUS = off(PSHADOW_CASTER, "radius"),
        CS_RESERVED = off(PSHADOW_CASTER, "reserved");
    private static final long PV_VIEW = off(PSHADOW_VIEW, "view"), PV_PROJECTION = off(PSHADOW_VIEW, "projection"),
        PV_VIEW_PROJECTION = off(PSHADOW_VIEW, "view_projection"), PV_REFRESH = off(PSHADOW_VIEW, "refresh"),
        PV_LAYER = off(PSHADOW_VIEW, "layer"), PV_CUBES = off(PSHADOW_VIEW, "cubes"),
        PV_CUBE_COUNT = off(PSHADOW_VIEW, "cube_count"), PV_CASTER_COUNT = off(PSHADOW_VIEW, "caster_count"),
        PV_CASTERS = off(PSHADOW_VIEW, "casters");
    private static final long SU_CASCADES = off(SUN_SETTINGS, "cascades"), SU_INTERVAL = off(SUN_SETTINGS, "interval"),
        SU_PHASE = off(SUN_SETTINGS, "phase"), SU_MOVE_FRACTION = off(SUN_SETTINGS, "stale_move_fraction"),
        SU_MOVE_MIN = off(SUN_SETTINGS, "stale_move_min"), SU_TURN_DOT = off(SUN_SETTINGS, "stale_turn_dot"),
        SU_FADE_START = off(SUN_SETTINGS, "fade_start"), SU_FADE_RANGE = off(SUN_SETTINGS, "fade_range"),
        SU_JUMP_DOT = off(SUN_SETTINGS, "key_jump_dot"), SU_RESERVED = off(SUN_SETTINGS, "reserved");
    private static final long SF_ENABLED = off(SUN_FRAME, "enabled"), SF_CHANGED = off(SUN_FRAME, "settings_changed"),
        SF_KEY = off(SUN_FRAME, "key_direction"), SF_FORWARD = off(SUN_FRAME, "forward"),
        SF_ANCHOR = off(SUN_FRAME, "anchor"), SF_RADIUS = off(SUN_FRAME, "radius");
    private static final long SP_ACTIVE = off(SUN_PLAN, "active"), SP_FADE = off(SUN_PLAN, "fade"),
        SP_UPDATE = off(SUN_PLAN, "update"), SP_FULL = off(SUN_PLAN, "full");
    private static final long SC_VIEW = off(SUN_COVER, "view"), SC_PROJECTION = off(SUN_COVER, "projection"),
        SC_ORIGIN = off(SUN_COVER, "origin"), SC_SPLITS = off(SUN_COVER, "split_far"), SC_NEAR = off(SUN_COVER, "near_distance"),
        SC_BACKUP = off(SUN_COVER, "caster_backup"), SC_RESOLUTION = off(SUN_COVER, "resolution");
    private static final long CA_CENTER = off(CASCADE, "center"), CA_RADIUS = off(CASCADE, "radius"),
        CA_SPLIT = off(CASCADE, "split_far"), CA_TEXEL = off(CASCADE, "texel");

    private static final String FAILURE;
    private static final MethodHandle ABI;
    private static final MethodHandle LAST_ERROR;
    private static final MethodHandle PULSE;
    private static final MethodHandle INTENSITY;
    private static final MethodHandle SELECT_DEFAULTS;
    private static final MethodHandle SELECT;
    private static final MethodHandle PACK;
    private static final MethodHandle L_CREATE;
    private static final MethodHandle L_PUBLISH;
    private static final MethodHandle L_SET_FLAGS;
    private static final MethodHandle L_BIND;
    private static final MethodHandle L_ATTACH;
    private static final MethodHandle L_BUFFER;
    private static final MethodHandle L_UPLOADS;
    private static final MethodHandle L_BLOCK;
    private static final MethodHandle L_DESTROY;
    private static final MethodHandle PS_DEFAULTS;
    private static final MethodHandle PS_CREATE;
    private static final MethodHandle PS_SET_SETTINGS;
    private static final MethodHandle PS_PLAN;
    private static final MethodHandle PS_VIEW_OF;
    private static final MethodHandle PS_COMMIT;
    private static final MethodHandle PS_BEGIN;
    private static final MethodHandle PS_TERRAIN;
    private static final MethodHandle PS_CASTERS;
    private static final MethodHandle PS_NO_CASTERS;
    private static final MethodHandle PS_COPIES;
    private static final MethodHandle PS_END;
    private static final MethodHandle PS_BIND;
    private static final MethodHandle PS_INVALIDATE;
    private static final MethodHandle PS_REFRESHES;
    private static final MethodHandle PS_DESTROY;
    private static final MethodHandle SUN_DEFAULTS;
    private static final MethodHandle SUN_CREATE;
    private static final MethodHandle SUN_SCHEDULE;
    private static final MethodHandle SUN_FIT;
    private static final MethodHandle SUN_INVALIDATE;
    private static final MethodHandle SUN_DESTROY;
    private static final MethodHandle IND_REBUILD;
    private static final MethodHandle IND_CREATE;
    private static final MethodHandle IND_RETAIN;
    private static final MethodHandle IND_CHECK;
    private static final MethodHandle IND_SUBMIT;
    private static final MethodHandle IND_BIND;
    private static final MethodHandle IND_VOLUME;
    private static final MethodHandle IND_RESET;
    private static final MethodHandle IND_REBUILDS;
    private static final MethodHandle IND_DESTROY;

    static {
        String failure = null;
        SymbolLookup lookup = null;
        Path lib = null;
        try {
            lib = CendaKernels.libraryPath().orElse(null);
            if (lib == null) {
                failure = "Open Mason native library not found (searched -Dcenda.kernels.path, CENDA_KERNELS_PATH, the "
                    + "build folders and the copy packaged in engine-core); build it with openmason-engine/cenda/build-kernels.sh";
            } else {
                lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                MethodHandle abi = Linker.nativeLinker().downcallHandle(
                    lookup.find("mlt_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no lights (mlt_abi_version missing)")),
                    FunctionDescriptor.of(I32));
                int have = (int) abi.invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Mason lights at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                }
            }
        } catch (Throwable t) {
            failure = "Mason lights failed to load: " + t;
            lookup = null;
        }
        List<String> missing = new ArrayList<>();
        ABI = handle(lookup, missing, "mlt_abi_version", FunctionDescriptor.of(I32));
        LAST_ERROR = handle(lookup, missing, "mlt_last_error", FunctionDescriptor.of(ADDR));
        PULSE = handle(lookup, missing, "mlt_light_pulse", FunctionDescriptor.of(F32, F32, F32));
        INTENSITY = handle(lookup, missing, "mlt_light_intensity", FunctionDescriptor.of(F32, F32, F32, F32));
        SELECT_DEFAULTS = handle(lookup, missing, "mlt_select_settings_default", FunctionDescriptor.of(I32, ADDR));
        SELECT = handle(lookup, missing, "mlt_select",
            FunctionDescriptor.of(I32, ADDR, ADDR, I32, ADDR, I32, ADDR, I32, ADDR));
        PACK = handle(lookup, missing, "mlt_lights_pack", FunctionDescriptor.of(I32, ADDR, ADDR, I32, I32, I32, ADDR, ADDR));
        L_CREATE = handle(lookup, missing, "mlt_lights_create", FunctionDescriptor.of(ADDR, I32));
        L_PUBLISH = handle(lookup, missing, "mlt_lights_publish", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32, ADDR));
        L_SET_FLAGS = handle(lookup, missing, "mlt_lights_set_flags", FunctionDescriptor.of(I32, ADDR, I32, I32));
        L_BIND = handle(lookup, missing, "mlt_lights_bind", FunctionDescriptor.of(I32, ADDR, I32));
        L_ATTACH = handle(lookup, missing, "mlt_lights_attach", FunctionDescriptor.of(I32, ADDR, I32, I32, I32));
        L_BUFFER = handle(lookup, missing, "mlt_lights_buffer", FunctionDescriptor.of(I32, ADDR));
        L_UPLOADS = handle(lookup, missing, "mlt_lights_uploads", FunctionDescriptor.of(I64, ADDR));
        L_BLOCK = handle(lookup, missing, "mlt_lights_block", FunctionDescriptor.of(I32, ADDR, ADDR));
        L_DESTROY = handle(lookup, missing, "mlt_lights_destroy", FunctionDescriptor.ofVoid(ADDR));
        PS_DEFAULTS = handle(lookup, missing, "mlt_pshadow_settings_default", FunctionDescriptor.of(I32, ADDR));
        PS_CREATE = handle(lookup, missing, "mlt_pshadow_create", FunctionDescriptor.of(ADDR, ADDR));
        PS_SET_SETTINGS = handle(lookup, missing, "mlt_pshadow_set_settings", FunctionDescriptor.of(I32, ADDR, ADDR));
        PS_PLAN = handle(lookup, missing, "mlt_pshadow_plan",
            FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32, ADDR, I32, ADDR, I32));
        PS_VIEW_OF = handle(lookup, missing, "mlt_pshadow_view_of", FunctionDescriptor.of(I32, ADDR, I32, I32, ADDR));
        PS_COMMIT = handle(lookup, missing, "mlt_pshadow_commit", FunctionDescriptor.of(I32, ADDR));
        PS_BEGIN = handle(lookup, missing, "mlt_pshadow_begin", FunctionDescriptor.of(I32, ADDR));
        PS_TERRAIN = handle(lookup, missing, "mlt_pshadow_terrain", FunctionDescriptor.of(I32, ADDR, I32, I32));
        PS_CASTERS = handle(lookup, missing, "mlt_pshadow_casters", FunctionDescriptor.of(I32, ADDR, I32, I32));
        PS_NO_CASTERS = handle(lookup, missing, "mlt_pshadow_no_casters", FunctionDescriptor.of(I32, ADDR, I32, I32));
        PS_COPIES = handle(lookup, missing, "mlt_pshadow_copies", FunctionDescriptor.of(I64, ADDR));
        PS_END = handle(lookup, missing, "mlt_pshadow_end", FunctionDescriptor.of(I32, ADDR, I32));
        PS_BIND = handle(lookup, missing, "mlt_pshadow_bind", FunctionDescriptor.of(I32, ADDR, I32));
        PS_INVALIDATE = handle(lookup, missing, "mlt_pshadow_invalidate", FunctionDescriptor.ofVoid(ADDR));
        PS_REFRESHES = handle(lookup, missing, "mlt_pshadow_refreshes", FunctionDescriptor.of(I64, ADDR));
        PS_DESTROY = handle(lookup, missing, "mlt_pshadow_destroy", FunctionDescriptor.ofVoid(ADDR));
        SUN_DEFAULTS = handle(lookup, missing, "mlt_sun_settings_default", FunctionDescriptor.of(I32, ADDR));
        SUN_CREATE = handle(lookup, missing, "mlt_sun_create", FunctionDescriptor.of(ADDR, ADDR));
        SUN_SCHEDULE = handle(lookup, missing, "mlt_sun_schedule", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR));
        SUN_FIT = handle(lookup, missing, "mlt_sun_fit", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR));
        SUN_INVALIDATE = handle(lookup, missing, "mlt_sun_invalidate", FunctionDescriptor.ofVoid(ADDR));
        SUN_DESTROY = handle(lookup, missing, "mlt_sun_destroy", FunctionDescriptor.ofVoid(ADDR));
        IND_REBUILD = handle(lookup, missing, "mlt_indirect_rebuild", FunctionDescriptor.of(I32, I32, ADDR, ADDR, F32, ADDR));
        IND_CREATE = handle(lookup, missing, "mlt_indirect_create", FunctionDescriptor.of(ADDR, I32));
        IND_RETAIN = handle(lookup, missing, "mlt_indirect_retain", FunctionDescriptor.of(I32, ADDR, I32));
        IND_CHECK = handle(lookup, missing, "mlt_indirect_check", FunctionDescriptor.of(I32, ADDR, I32, ADDR, I64, ADDR));
        IND_SUBMIT = handle(lookup, missing, "mlt_indirect_submit", FunctionDescriptor.of(I32, ADDR, I32, ADDR, F32));
        IND_BIND = handle(lookup, missing, "mlt_indirect_bind", FunctionDescriptor.of(I32, ADDR, I32));
        IND_VOLUME = handle(lookup, missing, "mlt_indirect_volume", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
        IND_RESET = handle(lookup, missing, "mlt_indirect_reset", FunctionDescriptor.ofVoid(ADDR));
        IND_REBUILDS = handle(lookup, missing, "mlt_indirect_rebuilds", FunctionDescriptor.of(I64, ADDR));
        IND_DESTROY = handle(lookup, missing, "mlt_indirect_destroy", FunctionDescriptor.ofVoid(ADDR));
        if (failure == null && !missing.isEmpty()) {
            failure = "Mason lights at " + lib + " lacks " + missing + "; rebuild with openmason-engine/cenda/build-kernels.sh";
        }
        if (failure == null) LOGGER.info("Mason lights (ABI {}) loaded from {}", EXPECTED_ABI, lib);
        FAILURE = failure;
    }

    private static volatile boolean glLoaded;

    private MasonLights() {
    }

    /** A symbol's downcall, or null (recorded in {@code missing}) when the library lacks it. */
    private static MethodHandle handle(SymbolLookup lookup, List<String> missing, String name, FunctionDescriptor fd) {
        if (lookup == null) return null;
        var symbol = lookup.find(name);
        if (symbol.isEmpty()) {
            missing.add(name);
            return null;
        }
        return Linker.nativeLinker().downcallHandle(symbol.get(), fd);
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
        try {
            return (int) ABI.invokeExact();
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Loads the GL table into the library once (cx_gl_load through {@link CendaRender}); a context must be current. */
    private static void ensureGl() {
        if (glLoaded) return;
        CendaRender.requireGl();
        glLoaded = true;
    }

    private static String lastError() {
        if (LAST_ERROR == null) return "unknown error";
        try {
            MemorySegment text = (MemorySegment) LAST_ERROR.invokeExact();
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
        try {
            return (float) PULSE.invokeExact(elapsed, period);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The intensity multiplier {@code floor + (1 - floor) * pulse} ({@code mlt_light_intensity}). */
    public static float intensity(float elapsed, float period, float floor) {
        requireAvailable();
        try {
            return (float) INTENSITY.invokeExact(elapsed, period, floor);
        } catch (Throwable t) {
            throw rethrow(t);
        }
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
            check((int) IND_REBUILD.invokeExact(size, c, source, radius, o), "mlt_indirect_rebuild");
            MemorySegment.copy(o, F32, 0, out, 0, (int) n);
        } catch (Throwable t) {
            throw rethrow(t);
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
            MemorySegment frame = arena.allocate(LIGHTS_FRAME);
            writeFrame(frame, originX, originY, originZ, radius, softCap, nightAmbient, dayAmbient);
            MemorySegment block = arena.allocate(F32, BLOCK_FLOATS);
            check((int) PACK.invokeExact(frame, lights.lights(), lights.count(), shadows ? 1 : 0, indirect ? 1 : 0,
                block, lights.published()), "mlt_lights_pack");
            MemorySegment.copy(block, F32, 0, out, 0, BLOCK_FLOATS);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private static void writeFrame(MemorySegment frame, long ox, long oy, long oz, float radius, float softCap,
                                   float nightAmbient, float dayAmbient) {
        frame.set(I64, LF_ORIGIN, ox);
        frame.set(I64, LF_ORIGIN + 8, oy);
        frame.set(I64, LF_ORIGIN + 16, oz);
        frame.set(F32, LF_RADIUS, radius);
        frame.set(F32, LF_SOFT_CAP, softCap);
        frame.set(F32, LF_NIGHT, nightAmbient);
        frame.set(F32, LF_DAY, dayAmbient);
    }

    /** {@code mlt_select_settings}: near slots (reserved included), far slots, and the local reach in blocks. */
    public record SelectSettings(int nearCapacity, int farCapacity, float localReach) {

        /** The engine's defaults ({@code mlt_select_settings_default}: 16 near, 64 far, reach 64). */
        public static SelectSettings defaults() {
            requireAvailable();
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment s = arena.allocate(SELECT_SETTINGS);
                check((int) SELECT_DEFAULTS.invokeExact(s), "mlt_select_settings_default");
                return new SelectSettings(s.get(I32, SS_NEAR), s.get(I32, SS_FAR), s.get(F32, SS_REACH));
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        void writeTo(MemorySegment s) {
            s.set(I32, SS_NEAR, nearCapacity);
            s.set(I32, SS_FAR, farCapacity);
            s.set(F32, SS_REACH, localReach);
            s.set(I32, SS_RESERVED, 0);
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
        private final NativeArray candidates = new NativeArray(CANDIDATE.byteSize(), 64);
        private final MemorySegment selections = arena.allocate(SELECTION, SELECTION_CAPACITY);
        private final MemorySegment settings = arena.allocate(SELECT_SETTINGS);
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
            long b = CANDIDATE.byteSize() * i;
            s.set(F64, b + CA_POSITION, x);
            s.set(F64, b + CA_POSITION + 8, y);
            s.set(F64, b + CA_POSITION + 16, z);
            s.set(I64, b + CA_TIE, t0);
            s.set(I64, b + CA_TIE + 8, t1);
            s.set(I64, b + CA_TIE + 16, t2);
            s.set(I32, b + CA_TIE_CLASS, tieClass);
            s.set(I32, b + CA_FLAGS, flags);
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
            try {
                check((int) SELECT.invokeExact(settings, eye, reservedNear, candidates.segment(), count, selections,
                    SELECTION_CAPACITY, outCount), "mlt_select");
            } catch (Throwable t) {
                throw rethrow(t);
            }
            selected = outCount.get(I32, 0);
            return selected;
        }

        /** Entries of the last {@link #select}. */
        public int selected() {
            return selected;
        }

        /** The candidate index of selection entry {@code i}. */
        public int candidate(int i) {
            return selections.get(I32, SELECTION.byteSize() * Objects.checkIndex(i, selected) + SE_CANDIDATE);
        }

        /** Whether selection entry {@code i} is in the near tier. */
        public boolean near(int i) {
            return selections.get(I32, SELECTION.byteSize() * Objects.checkIndex(i, selected) + SE_NEAR) != 0;
        }

        /** The ranked squared distance of selection entry {@code i}. */
        public float distanceSq(int i) {
            return selections.get(F32, SELECTION.byteSize() * Objects.checkIndex(i, selected) + SE_DISTANCE);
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

        private final NativeArray lights = new NativeArray(LIGHT.byteSize(), 32);
        private final NativeArray published = new NativeArray(PUBLISHED.byteSize(), 32);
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
            long o = LIGHT.byteSize() * i;
            s.set(F64, o + LI_POSITION, x);
            s.set(F64, o + LI_POSITION + 8, y);
            s.set(F64, o + LI_POSITION + 16, z);
            s.set(F32, o + LI_COLOR, r);
            s.set(F32, o + LI_COLOR + 4, g);
            s.set(F32, o + LI_COLOR + 8, b);
            s.set(F32, o + LI_PEAK, peak);
            s.set(F32, o + LI_PERIOD, period);
            s.set(F32, o + LI_FLOOR, floor);
            s.set(F32, o + LI_ELAPSED, elapsed);
            s.set(I32, o + LI_FAR, far ? 1 : 0);
            count = i + 1;
            return i;
        }

        public int count() {
            return count;
        }

        /** Light {@code i}'s near slot (its shadow and bounce slot) after the last publish/pack; -1 = far or dropped. */
        public int slot(int i) {
            return published.segment().get(I32, PUBLISHED.byteSize() * Objects.checkIndex(i, count) + PU_SLOT);
        }

        /** Light {@code i}'s pulse after the last publish/pack. */
        public float pulse(int i) {
            return published.segment().get(F32, PUBLISHED.byteSize() * Objects.checkIndex(i, count) + PU_PULSE);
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
        private final MemorySegment frame = arena.allocate(LIGHTS_FRAME);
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
            try {
                return new Block(created((MemorySegment) L_CREATE.invokeExact(binding), "mlt_lights_create"));
            } catch (Throwable t) {
                throw rethrow(t);
            }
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
            try {
                check((int) L_PUBLISH.invokeExact(live(), frame, lights.lights(), lights.count(), lights.published()),
                    "mlt_lights_publish");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * {@link #publish(long, long, long, float, float, float, float)} of a host's own light list (filled GL-free
         * elsewhere); its {@link LightBuffer#slot} / {@link LightBuffer#pulse} take the results.
         */
        public void publish(LightBuffer list, long originX, long originY, long originZ, float radius, float softCap,
                            float nightAmbient, float dayAmbient) {
            writeFrame(frame, originX, originY, originZ, radius, softCap, nightAmbient, dayAmbient);
            try {
                check((int) L_PUBLISH.invokeExact(live(), frame, list.lights(), list.count(), list.published()),
                    "mlt_lights_publish");
            } catch (Throwable t) {
                throw rethrow(t);
            }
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
            try {
                check((int) L_SET_FLAGS.invokeExact(live(), shadows ? 1 : 0, indirect ? 1 : 0), "mlt_lights_set_flags");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Binds the binding point to the frame's block, or ({@code none}) to an empty one for draws outside the world. */
        public void bind(boolean none) {
            try {
                check((int) L_BIND.invokeExact(live(), none ? 1 : 0), "mlt_lights_bind");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Points a linked program's block and its shadow / bounce samplers at this object's binding and units. */
        public void attach(int program, int shadowUnit, int indirectUnit) {
            try {
                check((int) L_ATTACH.invokeExact(live(), program, shadowUnit, indirectUnit), "mlt_lights_attach");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** The buffer's GL name. */
        public int buffer() {
            try {
                return (int) L_BUFFER.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Buffer uploads since creation. */
        public long uploads() {
            try {
                return (long) L_UPLOADS.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** The last published block, {@link #BLOCK_FLOATS} floats (tests). */
        public void readBlock(float[] out) {
            if (out.length < BLOCK_FLOATS) throw new IllegalArgumentException("readBlock: out needs " + BLOCK_FLOATS);
            if (block == null) block = arena.allocate(F32, BLOCK_FLOATS);
            try {
                check((int) L_BLOCK.invokeExact(live(), block), "mlt_lights_block");
            } catch (Throwable t) {
                throw rethrow(t);
            }
            MemorySegment.copy(block, F32, 0, out, 0, BLOCK_FLOATS);
        }

        /** Deletes the buffer; the GL context must be current. Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                L_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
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
                MemorySegment s = arena.allocate(PSHADOW_SETTINGS);
                check((int) PS_DEFAULTS.invokeExact(s), "mlt_pshadow_settings_default");
                return new PointShadowSettings(s.get(I32, PS_CAPACITY), s.get(I32, PS_RESOLUTION), s.get(F32, PS_RADIUS),
                    s.get(F32, PS_NEAR), s.get(F32, PS_CUBE_EDGE), s.get(F32, PS_OFFSET_FACTOR),
                    s.get(F32, PS_OFFSET_UNITS));
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        void writeTo(MemorySegment s) {
            s.set(I32, PS_CAPACITY, capacity);
            s.set(I32, PS_RESOLUTION, resolution);
            s.set(F32, PS_RADIUS, radius);
            s.set(F32, PS_NEAR, nearPlane);
            s.set(F32, PS_CUBE_EDGE, cubeEdge);
            s.set(F32, PS_OFFSET_FACTOR, offsetFactor);
            s.set(F32, PS_OFFSET_UNITS, offsetUnits);
            s.set(I32, PS_RESERVED, 0);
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
            MemorySegment.copy(s, F32, PV_VIEW, view, 0, 16);
            MemorySegment.copy(s, F32, PV_PROJECTION, projection, 0, 16);
            MemorySegment.copy(s, F32, PV_VIEW_PROJECTION, viewProjection, 0, 16);
            refresh = s.get(I32, PV_REFRESH) != 0;
            layer = s.get(I32, PV_LAYER);
            MemorySegment cubePtr = s.get(ADDR, PV_CUBES);
            int cc = s.get(I32, PV_CUBE_COUNT);
            cubeCount = cc > 0 && !cubePtr.equals(MemorySegment.NULL) ? cc : 0;
            cubes = cubeCount > 0 ? cubePtr.reinterpret(cubeCount * 4L) : MemorySegment.NULL;
            MemorySegment casterPtr = s.get(ADDR, PV_CASTERS);
            int kc = s.get(I32, PV_CASTER_COUNT);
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
        private final MemorySegment settings = arena.allocate(PSHADOW_SETTINGS);
        private final MemorySegment origin = arena.allocate(I64, 3);
        private final MemorySegment positions = arena.allocate(F32, MAX_NEAR * 3L);
        private final MemorySegment viewStruct = arena.allocate(PSHADOW_VIEW);
        private final NativeArray cubes = new NativeArray(PSHADOW_CUBE.byteSize(), 256);
        private final NativeArray casters = new NativeArray(PSHADOW_CASTER.byteSize(), 64);
        private final View view = new View();
        private int cubeCount;
        private int casterCount;

        private PointShadows(PointShadowSettings initial) {
            initial.writeTo(settings);
            try {
                ptr = created((MemorySegment) PS_CREATE.invokeExact(settings), "mlt_pshadow_create");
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
            try {
                check((int) PS_SET_SETTINGS.invokeExact(live(), settings), "mlt_pshadow_set_settings");
            } catch (Throwable t) {
                throw rethrow(t);
            }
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
            long b = PSHADOW_CUBE.byteSize() * i;
            s.set(I64, b + CU_IDENTITY, identity);
            s.set(I64, b + CU_MIN, minX);
            s.set(I64, b + CU_MIN + 8, minY);
            s.set(I64, b + CU_MIN + 16, minZ);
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
            long b = PSHADOW_CASTER.byteSize() * i;
            s.set(F64, b + CS_CENTER, cx);
            s.set(F64, b + CS_CENTER + 8, cy);
            s.set(F64, b + CS_CENTER + 16, cz);
            s.set(F32, b + CS_RADIUS, radius);
            s.set(I32, b + CS_RESERVED, 0);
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
            try {
                check((int) PS_PLAN.invokeExact(live(), origin, positions, count, cubes.segment(), cubeCount,
                    casters.segment(), casterCount), "mlt_pshadow_plan");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** The planned view of {@code light} (0..count-1), {@code face} (0..5), into the reused {@link View}. */
        public View view(int light, int face) {
            try {
                check((int) PS_VIEW_OF.invokeExact(live(), light, face, viewStruct), "mlt_pshadow_view_of");
            } catch (Throwable t) {
                throw rethrow(t);
            }
            view.readFrom(viewStruct);
            return view;
        }

        /** Records the plan's refreshed lights as cached without GL (what {@link #end} does), for tests. */
        public void commit() {
            try {
                check((int) PS_COMMIT.invokeExact(live()), "mlt_pshadow_commit");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Opens the pass (saves the GL state it changes, sets depth state). GL. */
        public void begin() {
            ensureGl();
            try {
                check((int) PS_BEGIN.invokeExact(live()), "mlt_pshadow_begin");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Binds and clears the cached terrain layer of (light, face); the host then draws its cubes. GL. */
        public void terrain(int light, int face) {
            try {
                check((int) PS_TERRAIN.invokeExact(live(), light, face), "mlt_pshadow_terrain");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Copies the cached layer into the live one and binds it; the host then draws the face's casters. GL. */
        public void casters(int light, int face) {
            try {
                check((int) PS_CASTERS.invokeExact(live(), light, face), "mlt_pshadow_casters");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /**
         * Nothing moving casts into this face this frame: instead of {@link #casters}. Copies the terrain only when
         * the live layer still shows a caster. GL.
         */
        public void noCasters(int light, int face) {
            try {
                check((int) PS_NO_CASTERS.invokeExact(live(), light, face), "mlt_pshadow_no_casters");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Live layers copied from the cached terrain so far (tests, profiling). */
        public long copies() {
            try {
                return (long) PS_COPIES.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Closes the pass: commits, restores the GL state, binds the live array on {@code unit}. GL. */
        public void end(int unit) {
            try {
                check((int) PS_END.invokeExact(live(), unit), "mlt_pshadow_end");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Binds the live array on {@code unit} (no-op before the first pass). GL. */
        public void bind(int unit) {
            ensureGl();
            try {
                check((int) PS_BIND.invokeExact(live(), unit), "mlt_pshadow_bind");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Forgets every cached terrain layer (a new world, a pause in the pass). */
        public void invalidate() {
            try {
                PS_INVALIDATE.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Terrain layers redrawn since creation. */
        public long refreshes() {
            try {
                return (long) PS_REFRESHES.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Frees the depth arrays (the GL context must be current if a pass ran). Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                PS_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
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
                MemorySegment s = arena.allocate(SUN_SETTINGS);
                check((int) SUN_DEFAULTS.invokeExact(s), "mlt_sun_settings_default");
                int[] interval = new int[MAX_CASCADES];
                int[] phase = new int[MAX_CASCADES];
                MemorySegment.copy(s, I32, SU_INTERVAL, interval, 0, MAX_CASCADES);
                MemorySegment.copy(s, I32, SU_PHASE, phase, 0, MAX_CASCADES);
                return new SunSettings(s.get(I32, SU_CASCADES), interval, phase, s.get(F32, SU_MOVE_FRACTION),
                    s.get(F32, SU_MOVE_MIN), s.get(F32, SU_TURN_DOT), s.get(F32, SU_FADE_START),
                    s.get(F32, SU_FADE_RANGE), s.get(F32, SU_JUMP_DOT));
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        void writeTo(MemorySegment s) {
            s.set(I32, SU_CASCADES, cascades);
            MemorySegment.copy(interval, 0, s, I32, SU_INTERVAL, MAX_CASCADES);
            MemorySegment.copy(phase, 0, s, I32, SU_PHASE, MAX_CASCADES);
            s.set(F32, SU_MOVE_FRACTION, staleMoveFraction);
            s.set(F32, SU_MOVE_MIN, staleMoveMin);
            s.set(F32, SU_TURN_DOT, staleTurnDot);
            s.set(F32, SU_FADE_START, fadeStart);
            s.set(F32, SU_FADE_RANGE, fadeRange);
            s.set(F32, SU_JUMP_DOT, keyJumpDot);
            s.set(I32, SU_RESERVED, 0);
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
            active = s.get(I32, SP_ACTIVE) != 0;
            fade = s.get(F32, SP_FADE);
            for (int i = 0; i < MAX_CASCADES; i++) update[i] = s.get(I32, SP_UPDATE + 4L * i) != 0;
            full = s.get(I32, SP_FULL) != 0;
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
        private final MemorySegment frame = arena.allocate(SUN_FRAME);
        private final MemorySegment planStruct = arena.allocate(SUN_PLAN);
        private final MemorySegment cover = arena.allocate(SUN_COVER);
        private final MemorySegment fitted = arena.allocate(CASCADE, MAX_CASCADES);
        private final int cascades;
        private final SunPlan plan = new SunPlan();

        private SunSchedule(SunSettings settings) {
            cascades = settings.cascades();
            try {
                MemorySegment s = arena.allocate(SUN_SETTINGS);
                settings.writeTo(s);
                ptr = created((MemorySegment) SUN_CREATE.invokeExact(s), "mlt_sun_create");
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
            frame.set(I32, SF_ENABLED, enabled ? 1 : 0);
            frame.set(I32, SF_CHANGED, settingsChanged ? 1 : 0);
            frame.set(F32, SF_KEY, kx);
            frame.set(F32, SF_KEY + 4, ky);
            frame.set(F32, SF_KEY + 8, kz);
            frame.set(F32, SF_FORWARD, fx);
            frame.set(F32, SF_FORWARD + 4, fy);
            frame.set(F32, SF_FORWARD + 8, fz);
            frame.set(F64, SF_ANCHOR, ax);
            frame.set(F64, SF_ANCHOR + 8, ay);
            frame.set(F64, SF_ANCHOR + 16, az);
            for (int i = 0; i < MAX_CASCADES; i++) frame.set(F32, SF_RADIUS + 4L * i, i < radii.length ? radii[i] : 0f);
            try {
                check((int) SUN_SCHEDULE.invokeExact(live(), frame, planStruct), "mlt_sun_schedule");
            } catch (Throwable t) {
                throw rethrow(t);
            }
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
                    cover.set(F32, SC_VIEW + 4L * (c * 4 + r), view.get(c, r));
                    cover.set(F32, SC_PROJECTION + 4L * (c * 4 + r), projection.get(c, r));
                }
            }
            cover.set(I64, SC_ORIGIN, RenderOrigin.blockX());
            cover.set(I64, SC_ORIGIN + 8, RenderOrigin.blockY());
            cover.set(I64, SC_ORIGIN + 16, RenderOrigin.blockZ());
            for (int i = 0; i < cascades; i++) cover.set(F32, SC_SPLITS + 4L * i, settings.splitFar(i));
            cover.set(F32, SC_NEAR, ShadowSettings.NEAR_DISTANCE);
            cover.set(F32, SC_BACKUP, settings.casterBackup());
            cover.set(I32, SC_RESOLUTION, settings.resolution());
            try {
                check((int) SUN_FIT.invokeExact(live(), cover, fitted), "mlt_sun_fit");
            } catch (Throwable t) {
                throw rethrow(t);
            }
            for (int i = 0; i < cascades; i++) {
                long at = CASCADE.byteSize() * i;
                ShadowCascade c = out[i];
                for (int k = 0; k < 16; k++) c.lightViewProjRender.set(k / 4, k % 4, fitted.get(F32, at + 4L * k));
                c.centerRender.set(fitted.get(F32, at + CA_CENTER), fitted.get(F32, at + CA_CENTER + 4), fitted.get(F32, at + CA_CENTER + 8));
                c.radius = fitted.get(F32, at + CA_RADIUS);
                c.splitFar = fitted.get(F32, at + CA_SPLIT);
                c.texelWorldSize = fitted.get(F32, at + CA_TEXEL);
            }
        }

        /** The next active frame refreshes every cascade (the scene was suspended). */
        public void invalidate() {
            try {
                SUN_INVALIDATE.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        @Override
        public void close() {
            if (ptr == null) return;
            try {
                SUN_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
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
            try {
                return new Indirect(created((MemorySegment) IND_CREATE.invokeExact(capacity), "mlt_indirect_create"));
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        private MemorySegment live() {
            if (ptr == null) throw new IllegalStateException("indirect closed");
            return ptr;
        }

        /** Slots &gt;= count are forgotten. */
        public void retain(int count) {
            try {
                MasonLights.check((int) IND_RETAIN.invokeExact(live(), count), "mlt_indirect_retain");
            } catch (Throwable t) {
                throw rethrow(t);
            }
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
            try {
                r = MasonLights.check((int) IND_CHECK.invokeExact(live(), slot, source, revision, origin),
                    "mlt_indirect_check");
            } catch (Throwable t) {
                throw rethrow(t);
            }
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
            try {
                return MasonLights.check((int) IND_SUBMIT.invokeExact(live(), slot, cells, radius),
                    "mlt_indirect_submit") == 1;
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Binds the atlas (3D R16F, 92 x 92 x 23) on texture {@code unit}. GL; refused before the first upload. */
        public void bind(int unit) {
            ensureGl();
            try {
                MasonLights.check((int) IND_BIND.invokeExact(live(), unit), "mlt_indirect_bind");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** The slot's last radiance, {@link #INDIRECT_CELLS} floats x fastest (GL-free). */
        public void volume(int slot, float[] out) {
            if (out.length < INDIRECT_CELLS) throw new IllegalArgumentException("volume: out needs " + INDIRECT_CELLS);
            if (volume == null) volume = arena.allocate(F32, INDIRECT_CELLS);
            try {
                MasonLights.check((int) IND_VOLUME.invokeExact(live(), slot, volume), "mlt_indirect_volume");
            } catch (Throwable t) {
                throw rethrow(t);
            }
            MemorySegment.copy(volume, F32, 0, out, 0, INDIRECT_CELLS);
        }

        /** Forgets every slot (a new world); the atlas is kept. */
        public void reset() {
            try {
                IND_RESET.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Volumes rebuilt since creation. */
        public long rebuilds() {
            try {
                return (long) IND_REBUILDS.invokeExact(live());
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Frees the volumes and the atlas (the GL context must be current if one was uploaded). Idempotent. */
        @Override
        public void close() {
            if (ptr == null) return;
            try {
                IND_DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw rethrow(t);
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
