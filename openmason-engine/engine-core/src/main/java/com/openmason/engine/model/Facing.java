package com.openmason.engine.model;

/**
 * A horizontal (cardinal) facing: the way a model's front points. The Java mirror of Cenda's cardinal
 * facing table ({@code cenda/nav.h} {@code cn_facing_*}, pinned constant for constant and function for
 * function by {@code FacingNativeParityTest}); pure Java so hosts can use it without the native library.
 *
 * <p>The model standard ({@link ModelFacing}): every model is authored with its front on -Z, right +X, up +Y,
 * so an unturned model faces {@link #NORTH}, and {@link #quarterTurns()} is how many JOML {@code rotateY}
 * quarter turns (+90 degrees each; one turn takes -Z to -X) bring the authored front round to this facing:
 * NORTH 0, WEST 1, SOUTH 2, EAST 3. North = -Z, south = +Z, east = +X, west = -X. No model carries a
 * correction: a model that does not face -Z is re-authored, not offset.
 */
public enum Facing {
    NORTH(0, 0, -1),
    WEST(1, -1, 0),
    SOUTH(2, 0, 1),
    EAST(3, 1, 0);

    private static final Facing[] BY_TURNS = {NORTH, WEST, SOUTH, EAST};

    private final int quarterTurns;
    private final int dx;
    private final int dz;

    Facing(int quarterTurns, int dx, int dz) {
        this.quarterTurns = quarterTurns;
        this.dx = dx;
        this.dz = dz;
    }

    /** Quarter turns about +Y (JOML {@code rotateY}) that bring an authored (-Z front) model round to this facing. */
    public int quarterTurns() {
        return quarterTurns;
    }

    /** The world X step this facing points along (-1, 0 or 1). */
    public int dx() {
        return dx;
    }

    /** The world Z step this facing points along (-1, 0 or 1). */
    public int dz() {
        return dz;
    }

    /**
     * The model yaw (degrees, JOML {@code rotateY}) of a model facing this way: {@code 90 * quarterTurns()}, in
     * [0, 360) - {@link ModelFacing#yawToward}{@code (dx, dz)} reduced to [0, 360).
     */
    public float yawDegrees() {
        return 90.0f * quarterTurns;
    }

    /** The facing of a model turned {@code quarterTurns} quarter turns from its authored front (any integer). */
    public static Facing ofQuarterTurns(int quarterTurns) {
        return BY_TURNS[Math.floorMod(quarterTurns, 4)];
    }

    /** The facing a half turn away. */
    public Facing opposite() {
        return ofQuarterTurns(quarterTurns + 2);
    }

    /** Parses a facing name (case-insensitive, surrounding blanks ignored); anything else is {@code fallback}. */
    public static Facing parse(String name, Facing fallback) {
        if (name != null) {
            String n = name.trim();
            for (Facing f : values()) {
                if (f.name().equalsIgnoreCase(n)) return f;
            }
        }
        return fallback;
    }

    /**
     * The facing of a viewer with this camera yaw (degrees), in the first-person camera convention (engine-modeling
     * {@code FirstPersonCameraController.getDirection}, Stonebreak's camera): horizontal front =
     * {@code (cos yaw, sin yaw)} on (x, z), so 0 is +X (EAST) and 90 is +Z (SOUTH). NOT the model yaw
     * ({@link #yawDegrees}) and not the editor's orbit cameras (eye = (sin yaw, cos yaw)).
     */
    public static Facing fromCameraYaw(float yawDegrees) {
        double yaw = Math.toRadians(yawDegrees);
        return fromLook((float) Math.cos(yaw), (float) Math.sin(yaw));
    }

    /**
     * The facing a horizontal look vector points at, by its dominant axis: |dx| > |dz| gives EAST / WEST by the
     * sign of dx, otherwise SOUTH when dz > 0 else NORTH (a tie goes to the Z axis; (0, 0) and NaN are NORTH).
     */
    public static Facing fromLook(float dx, float dz) {
        if (Math.abs(dx) > Math.abs(dz)) {
            return dx > 0 ? EAST : WEST;
        }
        return dz > 0 ? SOUTH : NORTH;
    }
}
