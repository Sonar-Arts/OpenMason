package com.openmason.engine.rendering.lighting;

import org.joml.FrustumIntersection;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Random;
import java.util.SplittableRandom;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assertions.fail;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The native point-shadow planner ({@code mlt_pshadow_plan}, OpenMason #131) against the Java pass it replaced:
 * Stonebreak's TorchShadowRenderer + TorchTerrainSnapshot over the engine's {@link FrozenPointShadowCache} and
 * {@link FrozenPointShadowProjection}. Every face's view, projection and view-projection bit for bit, the cubes each
 * face draws (near-cube selection in the order passed, then the face frustum), the casters each face sees, and which
 * lights refresh their cached terrain over multi-frame sequences. {@code commit()} after each frame stands in for the
 * GL pass. GL-free.
 *
 * <p>The caster rule has no Java original (the old entity pass culled against world positions); the reference here is
 * the documented one: the centre's render position (RenderOrigin's exact rule) within {@code radius + r} of the light
 * (squared, float) and inside the face frustum as a sphere.
 */
class PointShadowPlanParityTest {

    private static final float EDGE = 32f;

    @BeforeAll
    static void requireNative() {
        assumeTrue(MasonLights.isAvailable(), () -> "Mason lights unavailable: " + MasonLights.unavailableReason());
    }

    private record Cube(long identity, long minX, long minY, long minZ) {
    }

    private record Caster(double x, double y, double z, float r) {
    }

    /** One planned face as the old pass made it. */
    private record Face(Matrix4f view, Matrix4f projection, Matrix4f viewProjection, int[] cubes, int[] casters) {
    }

    /** The old Java pass's decisions (TorchShadowRenderer.render, frozen as a model). */
    private static final class OldPass {
        final FrozenPointShadowCache cache = new FrozenPointShadowCache(MasonLights.MAX_NEAR);
        /** TorchTerrainSnapshot per slot: the near cubes' identities in order, null = not valid. */
        final long[][] snapshots = new long[MasonLights.MAX_NEAR][];
        float radius;
        Matrix4f projection;
        // This frame's plan.
        int count;
        final Vector3f[] positions = new Vector3f[MasonLights.MAX_NEAR];
        final boolean[] refresh = new boolean[MasonLights.MAX_NEAR];
        final long[][] nearby = new long[MasonLights.MAX_NEAR][];
        final Face[][] faces = new Face[MasonLights.MAX_NEAR][6];

        OldPass(float radius) {
            setRadius(radius);
        }

        void setRadius(float r) {
            radius = r;
            projection = FrozenPointShadowProjection.projection(r, new Matrix4f());
        }

        /** suspend(): cache.invalidate() and every snapshot cleared. */
        void suspend() {
            cache.invalidate();
            Arrays.fill(snapshots, null);
        }

        void plan(long ox, long oy, long oz, float[] render, int n, List<Cube> cubes, List<Caster> casters) {
            count = n;
            cache.retain(n);
            for (int i = n; i < snapshots.length; i++) snapshots[i] = null;
            for (int i = 0; i < n; i++) {
                Vector3f position = new Vector3f(render[i * 3], render[i * 3 + 1], render[i * 3 + 2]);
                positions[i] = position;
                // collectNearbyChunks
                List<Integer> near = new ArrayList<>();
                for (int c = 0; c < cubes.size(); c++) {
                    Cube cube = cubes.get(c);
                    float x = (float) (cube.minX() - ox);
                    float y = (float) (cube.minY() - oy);
                    float z = (float) (cube.minZ() - oz);
                    float dx = position.x - Math.clamp(position.x, x, x + EDGE);
                    float dy = position.y - Math.clamp(position.y, y, y + EDGE);
                    float dz = position.z - Math.clamp(position.z, z, z + EDGE);
                    if (dx * dx + dy * dy + dz * dz < radius * radius) near.add(c);
                }
                long[] ids = near.stream().mapToLong(c -> cubes.get(c).identity()).toArray();
                nearby[i] = ids;
                refresh[i] = cache.needsRefresh(i, position) || snapshots[i] == null || !Arrays.equals(snapshots[i], ids);
                for (int face = 0; face < 6; face++) {
                    Matrix4f view = FrozenPointShadowProjection.view(position, face, new Matrix4f());
                    Matrix4f viewProjection = projection.mul(view, new Matrix4f());
                    FrustumIntersection frustum = new FrustumIntersection().set(viewProjection);
                    List<Integer> faceCubes = new ArrayList<>();
                    if (refresh[i]) {
                        for (int c : near) {
                            Cube cube = cubes.get(c);
                            float x = (float) (cube.minX() - ox);
                            float y = (float) (cube.minY() - oy);
                            float z = (float) (cube.minZ() - oz);
                            if (frustum.testAab(x, y, z, x + EDGE, y + EDGE, z + EDGE)) faceCubes.add(c);
                        }
                    }
                    List<Integer> faceCasters = new ArrayList<>();
                    for (int c = 0; c < casters.size(); c++) {
                        Caster k = casters.get(c);
                        float sx = render(k.x(), ox), sy = render(k.y(), oy), sz = render(k.z(), oz);
                        float dx = sx - position.x, dy = sy - position.y, dz = sz - position.z;
                        float reach = radius + k.r();
                        if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
                        if (frustum.testSphere(sx, sy, sz, k.r())) faceCasters.add(c);
                    }
                    faces[i][face] = new Face(view, new Matrix4f(projection), viewProjection,
                        faceCubes.stream().mapToInt(Integer::intValue).toArray(),
                        faceCasters.stream().mapToInt(Integer::intValue).toArray());
                }
            }
        }

        /** The pass ran: refreshed lights are cached (cache.rendered + snapshot.capture). */
        int commit() {
            int refreshed = 0;
            for (int i = 0; i < count; i++) {
                if (!refresh[i]) continue;
                cache.rendered(i, positions[i]);
                snapshots[i] = nearby[i].clone();
                refreshed++;
            }
            return refreshed;
        }
    }

    /** RenderOrigin.relative: the whole part subtracted in integers, the fraction kept exactly. */
    private static float render(double world, long origin) {
        long whole = (long) Math.floor(world);
        return (float) ((double) (whole - origin) + (world - whole));
    }

    private static MasonLights.PointShadowSettings settings(float radius, int resolution) {
        MasonLights.PointShadowSettings d = MasonLights.PointShadowSettings.defaults();
        assertEquals(0.05f, d.nearPlane(), "the old projection's near plane");
        return new MasonLights.PointShadowSettings(MasonLights.MAX_NEAR, resolution, radius, d.nearPlane(), EDGE,
            d.offsetFactor(), d.offsetUnits());
    }

    private static void load(MasonLights.PointShadows shadows, List<Cube> cubes, List<Caster> casters) {
        shadows.clearCubes();
        for (Cube c : cubes) shadows.addCube(c.identity(), c.minX(), c.minY(), c.minZ());
        shadows.clearCasters();
        for (Caster k : casters) shadows.addCaster(k.x(), k.y(), k.z(), k.r());
    }

    /** Plans both, compares every light and face; returns the refreshing lights. */
    private static boolean[] planAndCompare(MasonLights.PointShadows shadows, OldPass old, long ox, long oy, long oz,
                                            float[] render, int n, List<Cube> cubes, List<Caster> casters, String what) {
        load(shadows, cubes, casters);
        shadows.plan(ox, oy, oz, render, n);
        old.plan(ox, oy, oz, render, n, cubes, casters);
        float[] m = new float[16];
        boolean[] refreshes = new boolean[n];
        for (int i = 0; i < n; i++) {
            for (int face = 0; face < 6; face++) {
                String at = what + " light " + i + " face " + face + " at " + old.positions[i];
                MasonLights.View view = shadows.view(i, face);
                Face expected = old.faces[i][face];
                assertBits(expected.view().get(m), view.view(), at + " view");
                assertBits(expected.projection().get(m), view.projection(), at + " projection");
                assertBits(expected.viewProjection().get(m), view.viewProjection(), at + " viewProjection");
                assertEquals(old.refresh[i], view.refresh(), at + " refresh");
                assertEquals(i * 6 + face, view.layer(), at + " layer");
                int[] cubesSeen = new int[view.cubeCount()];
                for (int c = 0; c < cubesSeen.length; c++) cubesSeen[c] = view.cube(c);
                assertArrayEquals(expected.cubes(), cubesSeen, at + " cubes");
                int[] castersSeen = new int[view.casterCount()];
                for (int c = 0; c < castersSeen.length; c++) castersSeen[c] = view.caster(c);
                assertArrayEquals(expected.casters(), castersSeen, at + " casters");
            }
            refreshes[i] = old.refresh[i];
        }
        return refreshes;
    }

    private static void assertBits(float[] expected, float[] actual, String what) {
        for (int i = 0; i < 16; i++) {
            if (Float.floatToRawIntBits(expected[i]) != Float.floatToRawIntBits(actual[i])) {
                fail(what + ": element " + i + " native " + actual[i] + " vs Java " + expected[i] + "\nnative "
                    + Arrays.toString(actual) + "\nJava   " + Arrays.toString(expected));
            }
        }
    }

    // ---- scenes ---------------------------------------------------------------------------------

    private static long randomOrigin(SplittableRandom random) {
        long base = (random.nextBoolean() ? 1L : -1L) << 36;
        return base + random.nextLong(-5_000_000L, 5_000_000L);
    }

    /** A few hundred 32^3 cubes on the lattice round the render origin, some missing, in a shuffled order. */
    private static List<Cube> randomCubes(SplittableRandom random, long ox, long oy, long oz) {
        long bx = Math.floorDiv(ox, 32) * 32, by = Math.floorDiv(oy, 32) * 32, bz = Math.floorDiv(oz, 32) * 32;
        List<Cube> cubes = new ArrayList<>();
        double keep = random.nextDouble(0.5, 1.0);
        for (int x = -4; x < 4; x++) for (int y = -3; y < 3; y++) for (int z = -4; z < 4; z++) {
            if (random.nextDouble() < keep) cubes.add(new Cube(random.nextLong(), bx + 32L * x, by + 32L * y, bz + 32L * z));
        }
        Collections.shuffle(cubes, new Random(random.nextLong()));
        return cubes;
    }

    private static float randomCoordinate(SplittableRandom random, long origin) {
        return switch (random.nextInt(6)) {
            case 0 -> random.nextInt(-40, 41);                                       // whole blocks
            case 1 -> random.nextInt(-160, 161) / 4f + 0.125f;                       // quarter centres
            case 2 -> (float) (Math.floorDiv(origin, 32) * 32 + 32L * random.nextInt(-1, 2) - origin); // a cube face
            default -> (float) random.nextDouble(-40, 40);
        };
    }

    private static float[] randomLights(SplittableRandom random, int n, long ox, long oy, long oz) {
        float[] render = new float[MasonLights.MAX_NEAR * 3];
        for (int i = 0; i < n; i++) {
            if (i > 0 && random.nextInt(12) == 0) { // two lights at the same spot
                System.arraycopy(render, (i - 1) * 3, render, i * 3, 3);
                continue;
            }
            render[i * 3] = randomCoordinate(random, ox);
            render[i * 3 + 1] = randomCoordinate(random, oy);
            render[i * 3 + 2] = randomCoordinate(random, oz);
        }
        return render;
    }

    private static List<Caster> randomCasters(SplittableRandom random, long ox, long oy, long oz) {
        List<Caster> casters = new ArrayList<>();
        int n = random.nextInt(40);
        for (int i = 0; i < n; i++) {
            float r = random.nextInt(8) == 0 ? 0f : (float) random.nextDouble(0.1, 2.5);
            casters.add(new Caster(ox + random.nextDouble(-30, 30), oy + random.nextDouble(-30, 30),
                oz + random.nextDouble(-30, 30), r));
        }
        return casters;
    }

    @Test
    void randomScenesPlanTheOldViewsCubesAndCastersBitForBit() {
        SplittableRandom random = new SplittableRandom(0x5AD0_131L);
        float[] radii = {9.5f, 9.5f, 6f, 14.25f};
        int cubesDrawn = 0, castersSeen = 0;
        for (int scene = 0; scene < 120; scene++) {
            float radius = radii[scene % radii.length];
            long ox = randomOrigin(random), oy = random.nextLong(-1000, 1000), oz = randomOrigin(random);
            if (scene % 7 == 0) oy = randomOrigin(random);
            List<Cube> cubes = randomCubes(random, ox, oy, oz);
            List<Caster> casters = randomCasters(random, ox, oy, oz);
            int n = 1 + random.nextInt(MasonLights.MAX_NEAR);
            float[] render = randomLights(random, n, ox, oy, oz);
            try (MasonLights.PointShadows shadows = MasonLights.PointShadows.create(settings(radius, 256))) {
                OldPass old = new OldPass(radius);
                boolean[] refresh = planAndCompare(shadows, old, ox, oy, oz, render, n, cubes, casters, "scene " + scene);
                for (boolean r : refresh) assertTrue(r, "a fresh pass refreshes every light");
                for (int i = 0; i < n; i++) for (int f = 0; f < 6; f++) {
                    cubesDrawn += old.faces[i][f].cubes().length;
                    castersSeen += old.faces[i][f].casters().length;
                }
            }
        }
        assertTrue(cubesDrawn > 1000, "scenes must draw terrain (" + cubesDrawn + ")");
        assertTrue(castersSeen > 100, "scenes must see casters (" + castersSeen + ")");
    }

    @Test
    void multiFrameFuzzRefreshesExactlyWhenTheOldPassDid() {
        SplittableRandom random = new SplittableRandom(4242);
        float radius = 9.5f;
        long ox = randomOrigin(random), oy = 64, oz = randomOrigin(random);
        List<Cube> cubes = randomCubes(random, ox, oy, oz);
        List<Caster> casters = randomCasters(random, ox, oy, oz);
        int n = 8;
        float[] render = randomLights(random, MasonLights.MAX_NEAR, ox, oy, oz);
        int resolution = 256;
        long expectedRefreshes = 0;
        int refreshFrames = 0, quietFrames = 0;
        try (MasonLights.PointShadows shadows = MasonLights.PointShadows.create(settings(radius, resolution))) {
            OldPass old = new OldPass(radius);
            for (int frame = 0; frame < 400; frame++) {
                switch (random.nextInt(14)) {
                    case 0 -> { // a light moves (a carried one creeps, a placed one jumps)
                        int i = random.nextInt(MasonLights.MAX_NEAR), a = random.nextInt(3);
                        render[i * 3 + a] += random.nextBoolean() ? 0.01f : (float) random.nextDouble(-3, 3);
                    }
                    case 1 -> { // remeshes
                        for (int k = random.nextInt(1, 6); k > 0; k--) {
                            int c = random.nextInt(cubes.size());
                            Cube cube = cubes.get(c);
                            cubes.set(c, new Cube(random.nextLong(), cube.minX(), cube.minY(), cube.minZ()));
                        }
                    }
                    case 2 -> { // a cube unloads
                        if (cubes.size() > 10) cubes.remove(random.nextInt(cubes.size()));
                    }
                    case 3 -> { // the host's list comes in another order
                        Collections.shuffle(cubes, new Random(random.nextLong()));
                    }
                    case 4 -> n = random.nextInt(MasonLights.MAX_NEAR + 1);
                    case 5 -> casters = randomCasters(random, ox, oy, oz);
                    case 6 -> { // the pass paused (TorchShadowRenderer.suspend)
                        shadows.invalidate();
                        old.suspend();
                    }
                    case 7 -> { // shadow quality changed: new arrays, nothing cached survives
                        resolution = resolution == 256 ? 512 : 256;
                        shadows.setSettings(settings(radius, resolution));
                        old.cache.invalidate();
                    }
                    default -> {
                        // a quiet frame
                    }
                }
                boolean[] refresh = planAndCompare(shadows, old, ox, oy, oz, render, n, cubes, casters, "frame " + frame);
                shadows.commit();
                int refreshed = old.commit();
                expectedRefreshes += 6L * refreshed;
                assertEquals(expectedRefreshes, shadows.refreshes(), "frame " + frame + " terrain layers redrawn");
                boolean any = false;
                for (boolean r : refresh) any |= r;
                if (any) refreshFrames++; else quietFrames++;
            }
        }
        assertTrue(refreshFrames > 50 && quietFrames > 50,
            "the fuzz must mix refreshing and cached frames (" + refreshFrames + " / " + quietFrames + ")");
    }

    @Test
    void scriptedSequenceRefreshesOnlyWhatChanged() {
        long ox = (1L << 36) + 17, oy = 0, oz = -(1L << 36) - 5;
        long bx = Math.floorDiv(ox, 32) * 32, bz = Math.floorDiv(oz, 32) * 32;
        // Three lights well inside one column of cubes, far from each other.
        float[] render = new float[MasonLights.MAX_NEAR * 3];
        float[][] at = {{(float) (bx + 16 - ox), 16f, (float) (bz + 16 - oz)},
            {(float) (bx + 80 - ox), 16f, (float) (bz + 16 - oz)},
            {(float) (bx + 16 - ox), 16f, (float) (bz + 80 - oz)}};
        for (int i = 0; i < 3; i++) System.arraycopy(at[i], 0, render, i * 3, 3);
        List<Cube> cubes = new ArrayList<>();
        long id = 1;
        for (int x = -2; x < 5; x++) for (int y = -1; y < 2; y++) for (int z = -2; z < 5; z++) {
            cubes.add(new Cube(id++, bx + 32L * x, 32L * y, bz + 32L * z));
        }
        List<Caster> casters = List.of(new Caster((double) ox + at[0][0] + 2.5, 16.25, (double) oz + at[0][2] - 1.0, 0.9f));
        MasonLights.PointShadowSettings base = settings(9.5f, 256);
        try (MasonLights.PointShadows shadows = MasonLights.PointShadows.create(base)) {
            OldPass old = new OldPass(9.5f);
            // 1: a fresh pass draws every light's terrain.
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "first"), true, true, true);
            // 2: nothing changed: everything cached.
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "still"), false, false, false);
            // 3: light 0 moves a hundredth of a block.
            render[0] += 0.01f;
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "moved"), true, false, false);
            // 4: the cube light 1 sits in is remeshed (a new identity).
            int under1 = cubeAt(cubes, bx + 64, 0, bz);
            cubes.set(under1, new Cube(id++, cubes.get(under1).minX(), 0, cubes.get(under1).minZ()));
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "near remesh"), false, true, false);
            // 5: a cube none of them reaches is remeshed.
            int far = cubeAt(cubes, bx + 128, 32, bz + 128);
            cubes.set(far, new Cube(id++, cubes.get(far).minX(), 32, cubes.get(far).minZ()));
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "far remesh"), false, false, false);
            // 6: two lights drop out; the remaining one stays cached ..
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 1, cubes, casters, "dropped"), false);
            // 7: .. and the dropped slots were forgotten, so they come back refreshing.
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "back"), false, true, true);
            // 8: the pass paused: everything is drawn again.
            shadows.invalidate();
            old.suspend();
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "invalidated"), true, true, true);
            // 9: identical settings forget nothing.
            shadows.setSettings(base);
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "same settings"), false, false, false);
            // 10: a new resolution forgets everything.
            shadows.setSettings(settings(9.5f, 512));
            old.cache.invalidate();
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "resolution"), true, true, true);
            // 11: no lights at all forgets every slot (the old pass suspended).
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 0, cubes, casters, "none"));
            old.suspend();
            assertRefresh(frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "after none"), true, true, true);
            // A cached light draws no terrain but still sees its casters.
            frame(shadows, old, ox, oy, oz, render, 3, cubes, casters, "casters");
            int seen = 0;
            for (int f = 0; f < 6; f++) {
                MasonLights.View v = shadows.view(0, f);
                assertEquals(0, v.cubeCount(), "a cached light draws no terrain");
                seen += v.casterCount();
            }
            assertEquals(1, seen, "the caster beside light 0 is in exactly one face");
            assertThrows(IllegalArgumentException.class, () -> shadows.view(3, 0), "only planned lights have views");
        }
    }

    private static boolean[] frame(MasonLights.PointShadows shadows, OldPass old, long ox, long oy, long oz,
                                   float[] render, int n, List<Cube> cubes, List<Caster> casters, String what) {
        boolean[] refresh = planAndCompare(shadows, old, ox, oy, oz, render, n, cubes, casters, what);
        shadows.commit();
        old.commit();
        return refresh;
    }

    private static void assertRefresh(boolean[] actual, boolean... expected) {
        assertArrayEquals(expected, actual);
    }

    private static int cubeAt(List<Cube> cubes, long x, long y, long z) {
        for (int i = 0; i < cubes.size(); i++) {
            Cube c = cubes.get(i);
            if (c.minX() == x && c.minY() == y && c.minZ() == z) return i;
        }
        throw new AssertionError("no cube at " + x + ", " + y + ", " + z);
    }
}
