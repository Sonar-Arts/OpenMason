package com.openmason.engine.voxel.stamp.render;

/**
 * Single source of truth for face ID conventions used across the SBO pipeline.
 *
 * <p>Three coordinate systems interact in the SBO rendering pipeline:
 * <ul>
 *   <li><b>EditableModel</b> (editable model) — used by Open Mason during editing and in SBO file face mappings</li>
 *   <li><b>MMS</b> (Mighty Mesh System) — used at runtime for chunk mesh generation and face culling</li>
 *   <li><b>Atlas</b> — string-based face names used by the texture atlas metadata</li>
 * </ul>
 *
 * <p>This class provides conversions between all three systems and named constants
 * to eliminate magic numbers throughout the codebase.
 *
 * <p><b>Cube face ids follow the model standard (OMO 1.10, 2026-12-04):</b> a model's front is -Z,
 * so face 0 is the FRONT on -Z (north) and face 1 the BACK on +Z (south); 2 = -X (left), 3 = +X
 * (right), 4 = top, 5 = bottom. Before OMO 1.10 faces 0 and 1 were the other way round (0 = +Z).
 * Readers never correct an older file: assets are migrated on disk (ids 0 and 1 swapped, version
 * raised to 1.10), which keeps every side's texture where it was.
 */
public final class StampFaceConventions {

    private StampFaceConventions() {}

    // ── EditableModel Face IDs (Open Mason / SBO file format) ──

    /** EditableModel face 0: Front face (-Z direction, north; the model standard's front). */
    public static final int GMR_FRONT = 0;
    /** EditableModel face 1: Back face (+Z direction, south). */
    public static final int GMR_BACK = 1;
    /** EditableModel face 2: Left face (-X direction) */
    public static final int GMR_LEFT = 2;
    /** EditableModel face 3: Right face (+X direction) */
    public static final int GMR_RIGHT = 3;
    /** EditableModel face 4: Top face (+Y direction) */
    public static final int GMR_TOP = 4;
    /** EditableModel face 5: Bottom face (-Y direction) */
    public static final int GMR_BOTTOM = 5;

    // ── MMS Face IDs (Runtime chunk mesh generation) ──

    /** MMS face 0: Top face (+Y direction) */
    public static final int MMS_TOP = 0;
    /** MMS face 1: Bottom face (-Y direction) */
    public static final int MMS_BOTTOM = 1;
    /** MMS face 2: North face (-Z direction) */
    public static final int MMS_NORTH = 2;
    /** MMS face 3: South face (+Z direction) */
    public static final int MMS_SOUTH = 3;
    /** MMS face 4: East face (+X direction) */
    public static final int MMS_EAST = 4;
    /** MMS face 5: West face (-X direction) */
    public static final int MMS_WEST = 5;

    /** Total number of faces on a block. */
    public static final int FACE_COUNT = 6;

    /** MMS face indexed by [axis][sign], axis 0=X 1=Y 2=Z, sign 0=negative 1=positive. */
    private static final int[][] AXIS_TO_MMS = {
            {MMS_WEST, MMS_EAST},    // X
            {MMS_BOTTOM, MMS_TOP},   // Y
            {MMS_NORTH, MMS_SOUTH}   // Z
    };

    /** The opposite face of every MMS face, indexed by MMS face id. */
    private static final int[] MMS_OPPOSITE = {
            MMS_BOTTOM, MMS_TOP, MMS_SOUTH, MMS_NORTH, MMS_WEST, MMS_EAST
    };

    /** The axis (0=X, 1=Y, 2=Z) each MMS face is perpendicular to. */
    private static final int[] MMS_AXIS = {1, 1, 2, 2, 0, 0};

    /**
     * MMS face for an axis-aligned direction.
     *
     * @param axis     0=X, 1=Y, 2=Z
     * @param positive true for the +axis direction
     */
    public static int mmsFaceForAxis(int axis, boolean positive) {
        return AXIS_TO_MMS[Math.clamp(axis, 0, 2)][positive ? 1 : 0];
    }

    /** The face on the far side of the block from {@code mmsFaceId}. */
    public static int opposite(int mmsFaceId) {
        return MMS_OPPOSITE[Math.clamp(mmsFaceId, 0, 5)];
    }

    /** The axis (0=X, 1=Y, 2=Z) {@code mmsFaceId} is perpendicular to. */
    public static int axisOf(int mmsFaceId) {
        return MMS_AXIS[Math.clamp(mmsFaceId, 0, 5)];
    }

    // ── Atlas Face Names ──

    public static final String ATLAS_TOP = "top";
    public static final String ATLAS_BOTTOM = "bottom";
    public static final String ATLAS_NORTH = "north";
    public static final String ATLAS_SOUTH = "south";
    public static final String ATLAS_EAST = "east";
    public static final String ATLAS_WEST = "west";

    // ── EditableModel → MMS conversion ──

    /**
     * Static mapping table: EditableModel face index → MMS face index.
     * Index by EditableModel face ID to get corresponding MMS face ID.
     */
    private static final int[] GMR_TO_MMS = {
            MMS_NORTH,   // EditableModel 0 (FRONT -Z)  → MMS 2 (NORTH -Z)
            MMS_SOUTH,   // EditableModel 1 (BACK +Z)   → MMS 3 (SOUTH +Z)
            MMS_WEST,    // EditableModel 2 (LEFT -X)    → MMS 5 (WEST -X)
            MMS_EAST,    // EditableModel 3 (RIGHT +X)   → MMS 4 (EAST +X)
            MMS_TOP,     // EditableModel 4 (TOP +Y)     → MMS 0 (TOP +Y)
            MMS_BOTTOM   // EditableModel 5 (BOTTOM -Y)  → MMS 1 (BOTTOM -Y)
    };

    /**
     * Convert an editable-model face ID to the equivalent MMS face ID.
     *
     * @param gmrFaceId EditableModel face index (0-5)
     * @return MMS face index (0-5)
     */
    public static int gmrToMms(int gmrFaceId) {
        return GMR_TO_MMS[Math.clamp(gmrFaceId, 0, 5)];
    }

    // ── MMS → Atlas name conversion ──

    /** Atlas face names indexed by MMS face ID. */
    private static final String[] MMS_TO_ATLAS_NAME = {
            ATLAS_TOP,     // MMS 0
            ATLAS_BOTTOM,  // MMS 1
            ATLAS_NORTH,   // MMS 2
            ATLAS_SOUTH,   // MMS 3
            ATLAS_EAST,    // MMS 4
            ATLAS_WEST     // MMS 5
    };

    /**
     * Convert an MMS face ID to the atlas face name string.
     *
     * @param mmsFaceId MMS face index (0-5)
     * @return atlas face name ("top", "bottom", "north", "south", "east", "west")
     */
    public static String mmsToAtlasName(int mmsFaceId) {
        return MMS_TO_ATLAS_NAME[Math.clamp(mmsFaceId, 0, 5)];
    }

    // ── Atlas name → EditableModel conversion ──

    /**
     * Convert an atlas face name to the equivalent EditableModel face ID.
     *
     * @param atlasName atlas face name
     * @return EditableModel face index (0-5), or -1 if the name is not recognized
     */
    public static int atlasNameToGmr(String atlasName) {
        return switch (atlasName) {
            case ATLAS_NORTH -> GMR_FRONT;   // -Z
            case ATLAS_SOUTH -> GMR_BACK;    // +Z
            case ATLAS_WEST -> GMR_LEFT;     // -X
            case ATLAS_EAST -> GMR_RIGHT;    // +X
            case ATLAS_TOP -> GMR_TOP;       // +Y
            case ATLAS_BOTTOM -> GMR_BOTTOM; // -Y
            default -> -1;
        };
    }

    // ── Atlas name → MMS conversion (convenience) ──

    /**
     * Convert an atlas face name directly to the MMS face ID.
     *
     * @param atlasName atlas face name
     * @return MMS face index (0-5), or -1 if the name is not recognized
     */
    public static int atlasNameToMms(String atlasName) {
        return switch (atlasName) {
            case ATLAS_TOP -> MMS_TOP;
            case ATLAS_BOTTOM -> MMS_BOTTOM;
            case ATLAS_NORTH -> MMS_NORTH;
            case ATLAS_SOUTH -> MMS_SOUTH;
            case ATLAS_EAST -> MMS_EAST;
            case ATLAS_WEST -> MMS_WEST;
            default -> -1;
        };
    }
}
