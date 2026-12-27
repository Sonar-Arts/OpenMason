package com.openmason.engine.voxel.tiles;

import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.util.Arrays;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The binding: what crosses it arrives as it was. What the native side does with it is ctest {@code tile_array}'s. */
class BlockTilesTest {

    @BeforeEach
    void needsTheLibrary() {
        assumeTrue(BlockTiles.isAvailable());
    }

    private static int[] plain(int argb) {
        int[] out = new int[4];
        Arrays.fill(out, argb);
        return out;
    }

    private static int[] sides(int layer) {
        int[] out = new int[6];
        Arrays.fill(out, layer);
        return out;
    }

    @Test
    void imagesBecomeLayersAndFacesFindThem() throws IOException {
        try (BlockTiles tiles = new BlockTiles(2)) {
            tiles.begin();
            assertEquals(0, tiles.uniqueLayer(tiles.image(plain(0xFFFF00FF), 2, 2)));
            BufferedImage picture = new BufferedImage(2, 2, BufferedImage.TYPE_INT_ARGB);
            picture.setRGB(0, 0, 0x80112233);
            picture.setRGB(1, 0, 0xFF445566);
            ByteArrayOutputStream png = new ByteArrayOutputStream();
            ImageIO.write(picture, "png", png);
            int stone = tiles.layer(tiles.image(png.toByteArray()));
            int lit = tiles.layer(tiles.image(plain(0xFFFFEE00), 2, 2));
            int detail = tiles.layer(tiles.image(plain(0xFF000000), 2, 2));
            assertEquals(stone, tiles.layer(tiles.image(picture.getRGB(0, 0, 2, 2, null, 0, 2), 2, 2)));
            assertEquals(BlockTiles.NONE, tiles.image(new byte[] {1, 2, 3}));
            assertEquals(BlockTiles.NONE, tiles.image(new byte[0]));

            tiles.faces(3, null, sides(stone));
            tiles.faces(3, "Lit é", new int[] {lit, -1, -1, -1, -1, -1});
            tiles.authoredFaces(3, null, new int[] {0, 70}, new int[] {stone, detail});
            assertFalse(tiles.commitWithoutTexture());

            assertEquals(4, tiles.layerCount());
            assertEquals(0, tiles.texture());
            assertArrayEquals(new byte[] {0x11, 0x22, 0x33, (byte) 0x80, 0x44, 0x55, 0x66, -1, 0, 0, 0, 0, 0, 0, 0, 0},
                tiles.pixels(stone));
            assertEquals(stone, tiles.layerOf(3, null, 5));
            assertEquals(lit, tiles.layerOf(3, "Lit é", 0));
            assertEquals(stone, tiles.layerOf(3, "Lit é", 1));
            assertEquals(detail, tiles.layerOfAuthored(3, "Lit é", 70, 0));
            assertEquals(lit, tiles.layerOfAuthored(3, "Lit é", 71, 0));
            assertEquals(BlockTiles.MISSING_LAYER, tiles.layerOf(4, null, 0));
        }
    }

    @Test
    void aFillThatIsWrongLeavesTheLastOne() {
        try (BlockTiles tiles = new BlockTiles(2)) {
            assertThrows(IllegalArgumentException.class, () -> tiles.image(plain(0), 2, 2), "nothing begun");
            for (int i = 0; i < 2; i++) {
                tiles.begin();
                tiles.layer(tiles.image(plain(0), 2, 2));
                tiles.faces(1, null, sides(tiles.layer(tiles.image(plain(-1), 2, 2))));
                assertFalse(tiles.commitWithoutTexture());
            }
            tiles.begin();
            assertThrows(IllegalArgumentException.class, () -> tiles.faces(1, null, sides(7)));
            assertThrows(IllegalArgumentException.class, tiles::commitWithoutTexture);
            assertEquals(1, tiles.layerOf(1, null, 0));
            tiles.begin();
            tiles.faces(1, null, sides(tiles.layer(tiles.image(plain(0), 2, 2))));
            assertTrue(tiles.commitWithoutTexture());
            assertEquals(0, tiles.layerOf(1, null, 0));
        }
    }

    @Test
    void closedTilesSaySo() {
        BlockTiles tiles = new BlockTiles(2);
        tiles.close();
        tiles.close();
        assertThrows(IllegalStateException.class, () -> tiles.layerOf(1, null, 0));
    }
}
