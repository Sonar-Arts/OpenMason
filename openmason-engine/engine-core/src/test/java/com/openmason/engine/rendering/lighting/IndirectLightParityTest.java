package com.openmason.engine.rendering.lighting;

import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;

import java.util.Arrays;
import java.util.SplittableRandom;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assertions.fail;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The native bounce volume ({@code mlt_indirect_rebuild}, OpenMason #131) against the Java model it was ported from
 * ({@link FrozenIndirectLightVolume}): bit for bit over many random volumes, the old behavioural checks against the
 * native function, and the {@link MasonLights.Indirect} scheduler (quarter-block source cells, a host revision,
 * rebuild only when the cells or the source changed), GL-free.
 */
class IndirectLightParityTest {

    private static final int SIZE = MasonLights.INDIRECT_SIZE;

    @BeforeAll
    static void requireNative() {
        assumeTrue(MasonLights.isAvailable(), () -> "Mason lights unavailable: " + MasonLights.unavailableReason());
    }

    // ---- parity -------------------------------------------------------------------------------

    @Test
    void randomVolumesMatchTheFrozenJavaModelBitForBit() {
        SplittableRandom random = new SplittableRandom(0x131_1D1EL);
        float[] radii = {9.5f, 9.5f, 9.5f, 1f, 2.75f, 5f, 12f, 17.3f, 40f};
        int lit = 0;
        for (int volume = 0; volume < 400; volume++) {
            byte[] cells = randomCells(random, SIZE);
            int sources = 3;
            for (int s = 0; s < sources; s++) {
                float[] source = randomSource(random, cells, SIZE);
                float radius = radii[random.nextInt(radii.length)];
                if (assertParity(cells, SIZE, source, radius, "volume " + volume + " source " + s)) lit++;
            }
        }
        assertTrue(lit > 400, "the random scenes must exercise lit volumes (" + lit + " lit)");
    }

    @Test
    void otherVolumeSizesMatchTooIncludingTheSmallest() {
        SplittableRandom random = new SplittableRandom(77);
        for (int size : new int[]{3, 4, 5, 9, 15, 31}) {
            for (int volume = 0; volume < 30; volume++) {
                byte[] cells = randomCells(random, size);
                float[] source = randomSource(random, cells, size);
                assertParity(cells, size, source, size * 0.45f, "size " + size + " volume " + volume);
            }
        }
    }

    @Test
    void sourcesOnCellBoundariesAndExactCentresMatch() {
        SplittableRandom random = new SplittableRandom(5);
        for (int volume = 0; volume < 40; volume++) {
            byte[] cells = randomCells(random, SIZE);
            for (float[] source : new float[][]{{11f, 11f, 11f}, {11.5f, 11.5f, 11.5f}, {11f, 11.5f, 12f},
                    {0f, 11f, 11f}, {22.999998f, 11f, 11f}, {23f, 11f, 11f}, {-0.0f, 5f, 5f}, {11.125f, 10.875f, 11.375f},
                    {1f, 1f, 1f}, {21f, 21f, 21f}}) {
                assertParity(cells, SIZE, source, 9.5f, "volume " + volume + " source " + Arrays.toString(source));
            }
        }
    }

    /** True when the volume holds any light. */
    private static boolean assertParity(byte[] cells, int size, float[] source, float radius, String what) {
        FrozenIndirectLightVolume java = new FrozenIndirectLightVolume(size);
        for (int z = 0; z < size; z++) {
            for (int y = 0; y < size; y++) {
                for (int x = 0; x < size; x++) {
                    byte c = cells[(z * size + y) * size + x];
                    switch (c) {
                        case MasonLights.CELL_OPEN -> java.setCell(x, y, z, false, false);
                        case MasonLights.CELL_SOLID -> java.setCell(x, y, z, true, true);
                        case MasonLights.CELL_UNKNOWN -> java.setCell(x, y, z, true, false);
                        default -> throw new AssertionError("cell " + c);
                    }
                }
            }
        }
        java.rebuild(source[0], source[1], source[2], radius);
        float[] expected = java.data();
        float[] actual = new float[size * size * size];
        MasonLights.rebuildIndirect(size, cells, source[0], source[1], source[2], radius, actual);
        boolean any = false;
        for (int i = 0; i < actual.length; i++) {
            if (Float.floatToRawIntBits(actual[i]) != Float.floatToRawIntBits(expected[i])) {
                int x = i % size, y = (i / size) % size, z = i / (size * size);
                fail(what + ": cell (" + x + ", " + y + ", " + z + ") native " + actual[i] + " ("
                    + Integer.toHexString(Float.floatToRawIntBits(actual[i])) + ") vs Java " + expected[i] + " ("
                    + Integer.toHexString(Float.floatToRawIntBits(expected[i])) + "), source " + Arrays.toString(source)
                    + ", radius " + radius);
            }
            any |= actual[i] != 0f;
        }
        return any;
    }

    /** Walls, floors, rooms, pillars and sparse noise of solid and unknown cells, mixed per volume. */
    private static byte[] randomCells(SplittableRandom random, int size) {
        byte[] cells = new byte[size * size * size];
        int style = random.nextInt(6);
        double noise = switch (style) {
            case 0 -> 0.0;
            case 1 -> 0.02;
            case 2 -> 0.08;
            case 3 -> 0.25;
            default -> random.nextDouble(0.0, 0.12);
        };
        for (int i = 0; i < cells.length; i++) {
            if (random.nextDouble() < noise) cells[i] = random.nextInt(4) == 0 ? MasonLights.CELL_UNKNOWN : MasonLights.CELL_SOLID;
        }
        int features = random.nextInt(5);
        for (int f = 0; f < features; f++) {
            byte type = random.nextInt(5) == 0 ? MasonLights.CELL_UNKNOWN : MasonLights.CELL_SOLID;
            int axis = random.nextInt(3);
            int at = random.nextInt(size);
            switch (random.nextInt(4)) {
                case 0 -> { // a full plane (floor, ceiling, wall)
                    for (int a = 0; a < size; a++) for (int b = 0; b < size; b++) set(cells, size, axis, at, a, b, type);
                }
                case 1 -> { // a partial wall with an edge to light round
                    int from = random.nextInt(size), to = Math.min(size, from + 1 + random.nextInt(size));
                    for (int a = 0; a < size; a++) for (int b = from; b < to; b++) set(cells, size, axis, at, a, b, type);
                }
                case 2 -> { // a pillar
                    int u = random.nextInt(size), v = random.nextInt(size);
                    for (int a = 0; a < size; a++) set(cells, size, axis, a, u, v, type);
                }
                default -> { // a hollow room shell
                    int lo = random.nextInt(Math.max(1, size / 2)), hi = Math.min(size - 1, lo + 2 + random.nextInt(size));
                    for (int x = lo; x <= hi; x++) for (int y = lo; y <= hi; y++) for (int z = lo; z <= hi; z++) {
                        if (x == lo || x == hi || y == lo || y == hi || z == lo || z == hi) cells[(z * size + y) * size + x] = type;
                    }
                    if (random.nextBoolean() && hi - lo > 2) cells[(lo * size + (lo + 1)) * size + (lo + 1)] = MasonLights.CELL_OPEN;
                }
            }
        }
        return cells;
    }

    private static void set(byte[] cells, int size, int axis, int at, int a, int b, byte type) {
        int x, y, z;
        switch (axis) {
            case 0 -> { x = at; y = a; z = b; }
            case 1 -> { x = a; y = at; z = b; }
            default -> { x = a; y = b; z = at; }
        }
        cells[(z * size + y) * size + x] = type;
    }

    /** Free cells, cell boundaries, inside solids, near and past the edges. */
    private static float[] randomSource(SplittableRandom random, byte[] cells, int size) {
        float[] s = new float[3];
        int kind = random.nextInt(8);
        for (int a = 0; a < 3; a++) {
            s[a] = switch (kind) {
                case 0 -> random.nextInt(size);                               // a cell boundary
                case 1 -> random.nextInt(size) + 0.5f;                        // a cell centre
                case 2 -> (random.nextInt(size * 4) + 0.5f) / 4f;             // a quarter-cell centre
                case 3 -> random.nextBoolean() ? random.nextFloat() * 0.05f : size - random.nextFloat() * 0.05f;
                case 4 -> -1.5f + random.nextFloat() * (size + 3f);           // possibly outside
                default -> size / 2f - 3f + random.nextFloat() * 6f;          // around the light's cell
            };
        }
        if (random.nextInt(10) == 0) { // inside a solid, when there is one
            for (int tries = 0; tries < 50; tries++) {
                int i = random.nextInt(cells.length);
                if (cells[i] != MasonLights.CELL_OPEN) {
                    s[0] = i % size + random.nextFloat();
                    s[1] = (i / size) % size + random.nextFloat();
                    s[2] = i / (size * size) + random.nextFloat();
                    break;
                }
            }
        }
        return s;
    }

    // ---- the old behavioural checks, against the native function ------------------------------------

    /** A native volume addressed like the old Java one. */
    private static final class NativeVolume {
        final int size;
        final byte[] cells;
        final float[] light;

        NativeVolume(int size) {
            this.size = size;
            cells = new byte[size * size * size];
            light = new float[cells.length];
        }

        void set(int x, int y, int z, byte type) {
            cells[(z * size + y) * size + x] = type;
        }

        void rebuild(float sx, float sy, float sz, float radius) {
            MasonLights.rebuildIndirect(size, cells, sx, sy, sz, radius, light);
        }

        float get(int x, int y, int z) {
            return light[(z * size + y) * size + x];
        }
    }

    private static final int SMALL = 15;

    @Test
    void emptySpaceDoesNotInventReflectedLight() {
        NativeVolume volume = new NativeVolume(SMALL);
        volume.rebuild(5.5f, 5.5f, 5.5f, 9.5f);
        for (float value : volume.light) assertEquals(0, value);
    }

    @Test
    void illuminatedFloorReflectsWeakLightThatDecaysThroughAir() {
        NativeVolume volume = new NativeVolume(SMALL);
        for (int x = 0; x < SMALL; x++) for (int z = 0; z < SMALL; z++) volume.set(x, 2, z, MasonLights.CELL_SOLID);
        volume.rebuild(7.5f, 4.6f, 7.5f, 9.5f);
        assertTrue(volume.get(7, 3, 7) > .05f);
        assertTrue(volume.get(7, 3, 7) > volume.get(7, 4, 7));
        assertTrue(volume.get(7, 4, 7) > volume.get(7, 5, 7));
        assertEquals(0, volume.get(7, 2, 7), "solid floor contains no propagated light");
        for (float value : volume.light) assertTrue(value >= 0 && value <= MasonLights.INDIRECT_REFLECTANCE);
    }

    @Test
    void solidWallAndSealedRoomCannotReceiveLightThroughTheirWalls() {
        NativeVolume volume = new NativeVolume(SMALL);
        for (int y = 0; y < SMALL; y++) for (int z = 0; z < SMALL; z++) volume.set(7, y, z, MasonLights.CELL_SOLID);
        volume.rebuild(5.5f, 7.5f, 7.5f, 9.5f);
        assertTrue(volume.get(6, 7, 7) > .05f);
        for (int x = 7; x < SMALL; x++) for (int y = 0; y < SMALL; y++) for (int z = 0; z < SMALL; z++)
            assertEquals(0, volume.get(x, y, z), "wall must block seeds and propagation");
    }

    @Test
    void fillTravelsAroundAnExposedCornerAndFadesBehindIt() {
        NativeVolume volume = new NativeVolume(SMALL);
        for (int y = 0; y < SMALL; y++) for (int z = 4; z <= 8; z++) volume.set(7, y, z, MasonLights.CELL_SOLID);
        volume.rebuild(5.5f, 7.5f, 6.5f, 9.5f);
        float directlyReflected = volume.get(6, 7, 4);
        float aroundCorner = volume.get(8, 7, 4);
        assertTrue(aroundCorner > 0, "dim fill reaches behind the wall around its edge");
        assertTrue(aroundCorner < directlyReflected * .4f, "the detour loses energy");
        assertEquals(0, volume.get(9, 7, 6), "bounded bounce does not flood deep shadows");
        for (int y = 0; y < SMALL; y++) for (int z = 4; z <= 8; z++) volume.set(7, y, z, MasonLights.CELL_OPEN);
        volume.rebuild(5.5f, 7.5f, 6.5f, 9.5f);
        for (float value : volume.light) assertEquals(0, value, "removed surfaces leave no stale light");
    }

    @Test
    void unknownRegionsBlockButNeverReflectAndEnclosedSourcesEmitNothing() {
        NativeVolume volume = new NativeVolume(SMALL);
        for (int y = 0; y < SMALL; y++) for (int z = 0; z < SMALL; z++) volume.set(7, y, z, MasonLights.CELL_UNKNOWN);
        volume.rebuild(5.5f, 7.5f, 7.5f, 9.5f);
        for (float value : volume.light) assertEquals(0, value);
        volume.set(5, 7, 7, MasonLights.CELL_SOLID);
        volume.rebuild(5.5f, 7.5f, 7.5f, 9.5f);
        for (float value : volume.light) assertEquals(0, value);
    }

    @Test
    void refusedArgumentsAreIllegalArguments() {
        float[] out = new float[27];
        assertThrows(IllegalArgumentException.class, () -> MasonLights.rebuildIndirect(2, new byte[8], 1, 1, 1, 9.5f, out));
        assertThrows(IllegalArgumentException.class,
            () -> MasonLights.rebuildIndirect(3, new byte[27], 1, 1, 1, 0f, out), "radius must be > 0");
        assertThrows(IllegalArgumentException.class,
            () -> MasonLights.rebuildIndirect(3, new byte[27], Float.NaN, 1, 1, 9.5f, out), "finite source");
        byte[] bad = new byte[27];
        bad[4] = 3;
        assertThrows(IllegalArgumentException.class, () -> MasonLights.rebuildIndirect(3, bad, 1, 1, 1, 9.5f, out));
    }

    // ---- the scheduler ------------------------------------------------------------------------

    private static final int CELLS = MasonLights.INDIRECT_CELLS;

    /** A floor under the light and a wall beside it: a lit volume. */
    private static byte[] room() {
        byte[] cells = new byte[CELLS];
        for (int z = 0; z < SIZE; z++) for (int x = 0; x < SIZE; x++) cells[(z * SIZE + 8) * SIZE + x] = MasonLights.CELL_SOLID;
        for (int z = 0; z < SIZE; z++) for (int y = 0; y < SIZE; y++) cells[(z * SIZE + y) * SIZE + 14] = MasonLights.CELL_SOLID;
        return cells;
    }

    @Test
    void checkAsksOnceThenOnlyForAMoveOrANewRevision() {
        try (MasonLights.Indirect indirect = MasonLights.Indirect.create(4)) {
            byte[] cells = room();
            assertTrue(indirect.check(0, 100.3f, 64.6f, -20.2f, 7), "a fresh slot asks for its cells");
            assertEquals(100 - 11, indirect.originX());
            assertEquals(64 - 11, indirect.originY());
            assertEquals(-21 - 11, indirect.originZ());
            assertTrue(indirect.submit(0, cells, 9.5f), "the first submit builds");
            assertEquals(1, indirect.rebuilds());

            assertFalse(indirect.check(0, 100.3f, 64.6f, -20.2f, 7), "same quarter cell + same revision: no ask");
            assertFalse(indirect.check(0, 100.49f, 64.74f, -20.01f, 7), "a move inside the quarter cell: no ask");
            assertThrows(IllegalStateException.class, () -> indirect.submit(0, cells, 9.5f),
                "a submit nobody asked for is out of order");

            assertTrue(indirect.check(0, 100.3f, 64.6f, -20.2f, 8), "a new revision asks again");
            assertFalse(indirect.submit(0, cells.clone(), 9.5f), "identical cells: nothing to rebuild");
            assertEquals(1, indirect.rebuilds());

            assertTrue(indirect.check(0, 100.3f, 64.6f, -20.2f, 9));
            byte[] edited = cells.clone();
            edited[(12 * SIZE + 12) * SIZE + 12] = MasonLights.CELL_SOLID;
            assertTrue(indirect.submit(0, edited, 9.5f), "a changed cell rebuilds");
            assertEquals(2, indirect.rebuilds());

            assertTrue(indirect.check(0, 100.55f, 64.6f, -20.2f, 9), "a quarter-block move asks");
            assertTrue(indirect.submit(0, edited, 9.5f), "a moved source rebuilds even with identical cells");
            assertEquals(3, indirect.rebuilds());

            // Other slots are independent.
            assertTrue(indirect.check(1, 100.55f, 64.6f, -20.2f, 9), "slot 1 is fresh");
            assertTrue(indirect.submit(1, edited, 9.5f));
            assertFalse(indirect.check(0, 100.55f, 64.6f, -20.2f, 9));

            indirect.retain(1);
            assertFalse(indirect.check(0, 100.55f, 64.6f, -20.2f, 9), "retained slots keep their volume");
            assertTrue(indirect.check(1, 100.55f, 64.6f, -20.2f, 9), "retain forgets the slots past the count");
            assertThrows(IllegalStateException.class, () -> indirect.volume(1, new float[CELLS]),
                "a forgotten slot holds no volume");

            indirect.reset();
            assertTrue(indirect.check(0, 100.55f, 64.6f, -20.2f, 9), "reset forgets every slot");
        }
    }

    @Test
    void theSlotVolumeIsAOneShotRebuildFromTheQuarterCellCentre() {
        SplittableRandom random = new SplittableRandom(131);
        try (MasonLights.Indirect indirect = MasonLights.Indirect.create(16)) {
            float[] volume = new float[CELLS];
            float[] expected = new float[CELLS];
            for (int round = 0; round < 60; round++) {
                int slot = random.nextInt(16);
                float sx = (float) random.nextDouble(-3000, 3000);
                float sy = (float) random.nextDouble(-60, 300);
                float sz = (float) random.nextDouble(-3000, 3000);
                if (round % 5 == 0) sx = Math.round(sx * 4) / 4f; // exactly on a quarter boundary
                float radius = round % 3 == 0 ? 9.5f : (float) random.nextDouble(2, 14);
                assertTrue(indirect.check(slot, sx, sy, sz, round), "a new revision always asks");
                int ox = indirect.originX(), oy = indirect.originY(), oz = indirect.originZ();
                assertEquals((int) Math.floor(sx) - 11, ox);
                assertEquals((int) Math.floor(sy) - 11, oy);
                assertEquals((int) Math.floor(sz) - 11, oz);
                byte[] cells = randomCells(random, SIZE);
                boolean rebuilt = indirect.submit(slot, cells, radius);
                if (!rebuilt) continue; // same source cell and identical cells as last time: kept
                indirect.volume(slot, volume);
                int qx = (int) Math.floor(sx * 4f), qy = (int) Math.floor(sy * 4f), qz = (int) Math.floor(sz * 4f);
                float lx = (qx + 0.5f) / 4f - ox, ly = (qy + 0.5f) / 4f - oy, lz = (qz + 0.5f) / 4f - oz;
                MasonLights.rebuildIndirect(SIZE, cells, lx, ly, lz, radius, expected);
                for (int i = 0; i < CELLS; i++) {
                    assertEquals(Float.floatToRawIntBits(expected[i]), Float.floatToRawIntBits(volume[i]),
                        "round " + round + " cell " + i);
                }
                // And the one-shot rebuild is the frozen Java model.
                assertParity(cells, SIZE, new float[]{lx, ly, lz}, radius, "scheduled round " + round);
            }
        }
    }
}
