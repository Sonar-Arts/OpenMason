package com.openmason.engine.rendering.sprite;

import org.junit.jupiter.api.Test;

import java.awt.image.BufferedImage;
import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Random;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * Sprites face -Z, the model standard (2026-12-04). Every sprite producer's output is EXACTLY its pre-2026-12-04
 * (+Z front) output turned half a turn about +Y - x -> -x and z -> -z on positions and normals - with everything
 * else (order, colours, texel coordinates, UVs, indices, face ids, directions) unchanged:
 * <ul>
 *   <li>{@link SpriteVoxels} and {@link VoxelMesh} against frozen copies of their old code (below);</li>
 *   <li>{@link SpriteMesher} against outputs of the old native mesher + the old parameter mapping, frozen in
 *       {@code /sprite/sprite-mesher-pre-minus-z.txt} before the change (native-gated).</li>
 * </ul>
 */
class SpriteMinusZFrontTest {

    // ---- frozen copies of the +Z-front code (2026-12-04, before the turn) -------------------------------------

    /** SpriteVoxels.voxelize before 2026-12-04: positions only (everything else is compared against the new one). */
    private static List<float[]> oldVoxelPositions(BufferedImage sprite) {
        List<float[]> out = new ArrayList<>();
        int width = sprite.getWidth();
        int height = sprite.getHeight();
        float startX = -(width * SpriteVoxels.SPRITE_SCALE) / 2.0f;
        float startY = -(height * SpriteVoxels.SPRITE_SCALE) / 2.0f;
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                int alpha = (sprite.getRGB(x, y) >> 24) & 0xFF;
                if (alpha < SpriteVoxels.ALPHA_THRESHOLD) continue;
                out.add(new float[]{startX + (x * SpriteVoxels.SPRITE_SCALE),
                    startY + ((height - 1 - y) * SpriteVoxels.SPRITE_SCALE) + SpriteVoxels.VERTICAL_OFFSET,
                    (y * width + x) * 0.0001f});
            }
        }
        return out;
    }

    /** VoxelMesh.createMesh's vertices before 2026-12-04 (x,y,z, nx,ny,nz, u,v; 6 faces per voxel). */
    private static void oldVoxelMesh(List<float[]> positions, float[] palette, float size,
                                     List<Float> v, List<Integer> idx) {
        int vi = 0;
        for (int k = 0; k < positions.size(); k++) {
            float x = positions.get(k)[0], y = positions.get(k)[1], z = positions.get(k)[2];
            float p = palette[k];
            vi = face(v, idx, vi, x - size/2, y - size/2, z + size/2, x + size/2, y - size/2, z + size/2,
                x + size/2, y + size/2, z + size/2, x - size/2, y + size/2, z + size/2, 0, 0, 1, p);
            vi = face(v, idx, vi, x + size/2, y - size/2, z - size/2, x - size/2, y - size/2, z - size/2,
                x - size/2, y + size/2, z - size/2, x + size/2, y + size/2, z - size/2, 0, 0, -1, p);
            vi = face(v, idx, vi, x - size/2, y - size/2, z - size/2, x - size/2, y - size/2, z + size/2,
                x - size/2, y + size/2, z + size/2, x - size/2, y + size/2, z - size/2, -1, 0, 0, p);
            vi = face(v, idx, vi, x + size/2, y - size/2, z + size/2, x + size/2, y - size/2, z - size/2,
                x + size/2, y + size/2, z - size/2, x + size/2, y + size/2, z + size/2, 1, 0, 0, p);
            vi = face(v, idx, vi, x - size/2, y + size/2, z + size/2, x + size/2, y + size/2, z + size/2,
                x + size/2, y + size/2, z - size/2, x - size/2, y + size/2, z - size/2, 0, 1, 0, p);
            vi = face(v, idx, vi, x - size/2, y - size/2, z - size/2, x + size/2, y - size/2, z - size/2,
                x + size/2, y - size/2, z + size/2, x - size/2, y - size/2, z + size/2, 0, -1, 0, p);
        }
    }

    private static int face(List<Float> v, List<Integer> idx, int start, float x1, float y1, float z1, float x2,
                            float y2, float z2, float x3, float y3, float z3, float x4, float y4, float z4,
                            float nx, float ny, float nz, float paletteU) {
        float[][] c = {{x1, y1, z1}, {x2, y2, z2}, {x3, y3, z3}, {x4, y4, z4}};
        for (float[] p : c) {
            v.add(p[0]); v.add(p[1]); v.add(p[2]);
            v.add(nx); v.add(ny); v.add(nz);
            v.add(0.5f); v.add(0.5f);
        }
        idx.add(start); idx.add(start + 1); idx.add(start + 2);
        idx.add(start); idx.add(start + 2); idx.add(start + 3);
        return start + 4;
    }

    // ---- helpers --------------------------------------------------------------------------------------------------

    private static BufferedImage sprite(int w, int h, long seed) {
        BufferedImage img = new BufferedImage(w, h, BufferedImage.TYPE_INT_ARGB);
        Random r = new Random(seed);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                img.setRGB(x, y, r.nextInt(100) < 60 ? (0xFF000000 | r.nextInt(0xFFFFFF)) : (r.nextInt(14) << 24));
            }
        }
        return img;
    }

    /** {@code turned} is {@code old} with every stride-3 x and z negated (bit for bit, signed zeros aside). */
    private static void assertTurned(float[] old, float[] turned, String what) {
        assertEquals(old.length, turned.length, what + " length");
        for (int i = 0; i < old.length; i++) {
            float want = i % 3 == 1 ? old[i] : -old[i];
            assertEquals(want, turned[i], 0f, what + "[" + i + "]");
        }
    }

    // ---- SpriteVoxels + VoxelMesh ---------------------------------------------------------------------------------

    @Test
    void spriteVoxelsAreTheOldVoxelsTurnedHalfATurn() {
        for (long seed = 1; seed <= 6; seed++) {
            BufferedImage img = sprite(3 + (int) seed * 2, 4 + (int) seed, seed);
            List<float[]> old = oldVoxelPositions(img);
            List<VoxelData> now = SpriteVoxels.voxelize(img, argb -> (argb & 0xFF) / 255f);
            assertEquals(old.size(), now.size());
            for (int i = 0; i < old.size(); i++) {
                VoxelData v = now.get(i);
                assertTurned(old.get(i), new float[]{v.getPosition().x, v.getPosition().y, v.getPosition().z},
                    "voxel " + i);
            }
        }
    }

    @Test
    void voxelMeshIsTheOldMeshTurnedHalfATurn() {
        BufferedImage img = sprite(9, 7, 42);
        List<VoxelData> voxels = SpriteVoxels.voxelize(img, argb -> (argb & 0xFF) / 255f);
        List<float[]> oldPositions = oldVoxelPositions(img);
        float[] palette = new float[voxels.size()];
        for (int i = 0; i < palette.length; i++) palette[i] = voxels.get(i).getPaletteCoordinate();

        List<Float> wantV = new ArrayList<>();
        List<Integer> wantI = new ArrayList<>();
        oldVoxelMesh(oldPositions, palette, SpriteVoxels.VOXEL_SIZE, wantV, wantI);
        List<Float> haveV = new ArrayList<>();
        List<Integer> haveI = new ArrayList<>();
        VoxelMesh.appendGeometry(voxels, SpriteVoxels.VOXEL_SIZE, haveV, haveI);

        assertEquals(wantI, haveI, "indices");
        assertEquals(wantV.size(), haveV.size());
        for (int i = 0; i < wantV.size(); i++) {
            int k = i % 8;   // x y z nx ny nz u v
            float want = (k == 0 || k == 2 || k == 3 || k == 5) ? -wantV.get(i) : wantV.get(i);
            assertEquals(want, haveV.get(i), 0f, "vertex float " + i);
        }
    }

    // ---- SpriteMesher (native) ------------------------------------------------------------------------------------

    @Test
    void spriteMesherIsTheFrozenOldMeshTurnedHalfATurn() throws IOException {
        assumeTrue(SpriteMesher.isAvailable(), () -> "native sprite mesher: " + SpriteMesher.unavailableReason());
        int cases = 0;
        try (InputStream in = getClass().getResourceAsStream("/sprite/sprite-mesher-pre-minus-z.txt")) {
            assertNotNull(in);
            BufferedReader r = new BufferedReader(new InputStreamReader(in, StandardCharsets.UTF_8));
            String line;
            while ((line = r.readLine()) != null) {
                String[] head = line.split(" ");
                if (!head[0].equals("case")) continue;
                int w = Integer.parseInt(head[2]);
                int h = Integer.parseInt(head[3]);
                String[] argbTok = r.readLine().split(" ");
                int[] argb = new int[w * h];
                for (int i = 0; i < argb.length; i++) argb[i] = Integer.parseUnsignedInt(argbTok[i + 1], 16);
                String[] p = r.readLine().split(" ");
                SpriteMesher.Params params = new SpriteMesher.Params(bits(p[1]), bits(p[2]), bits(p[3]), bits(p[4]),
                    bits(p[5]), Integer.parseInt(p[6]), Boolean.parseBoolean(p[7]));
                float[] pos = floats(r.readLine());
                float[] uv = floats(r.readLine());
                float[] nrm = floats(r.readLine());
                int[] idx = ints(r.readLine());
                int[] faces = ints(r.readLine());
                int[] dirs = ints(r.readLine());
                int[] texels = ints(r.readLine());

                SpriteMesh now = SpriteMesher.mesh(argb, w, h, params);
                String c = head[1];
                assertTurned(pos, now.positions(), c + " positions");
                assertTurned(nrm, now.normals(), c + " normals");
                assertArrayEquals(uv, now.uvs(), 0f, c + " uvs");
                assertArrayEquals(idx, now.indices(), c + " indices");
                assertArrayEquals(faces, now.triangleFaceIds(), c + " face ids");
                assertArrayEquals(dirs, now.quadDirections(), c + " directions");
                assertArrayEquals(texels, now.quadTexels(), c + " texels");
                cases++;
            }
        }
        assertEquals(6, cases);
    }

    private static float bits(String hex) {
        return Float.intBitsToFloat(Integer.parseUnsignedInt(hex, 16));
    }

    private static float[] floats(String line) {
        String[] t = line.split(" ");
        float[] out = new float[Integer.parseInt(t[1])];
        for (int i = 0; i < out.length; i++) out[i] = bits(t[i + 2]);
        return out;
    }

    private static int[] ints(String line) {
        String[] t = line.split(" ");
        int[] out = new int[Integer.parseInt(t[1])];
        for (int i = 0; i < out.length; i++) out[i] = Integer.parseInt(t[i + 2]);
        return out;
    }
}
