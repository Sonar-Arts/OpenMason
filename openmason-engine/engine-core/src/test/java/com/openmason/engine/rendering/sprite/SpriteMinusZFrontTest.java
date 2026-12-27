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
 * Sprites face -Z, the model standard (2026-12-04): a sprite mesh is EXACTLY its pre-2026-12-04 (+Z front) one turned
 * half a turn about +Y - x -> -x and z -> -z on positions and normals - with everything else (order, UVs, indices, face
 * ids, directions) unchanged. {@link SpriteMesher} against outputs of the old native mesher + the old parameter mapping,
 * frozen in {@code /sprite/sprite-mesher-pre-minus-z.txt} before the change (native-gated).
 */
class SpriteMinusZFrontTest {

    // ---- helpers --------------------------------------------------------------------------------------------------

    /** {@code turned} is {@code old} with every stride-3 x and z negated (bit for bit, signed zeros aside). */
    private static void assertTurned(float[] old, float[] turned, String what) {
        assertEquals(old.length, turned.length, what + " length");
        for (int i = 0; i < old.length; i++) {
            float want = i % 3 == 1 ? old[i] : -old[i];
            assertEquals(want, turned[i], 0f, what + "[" + i + "]");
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
