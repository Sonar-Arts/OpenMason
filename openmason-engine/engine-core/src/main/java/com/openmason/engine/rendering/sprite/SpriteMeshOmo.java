package com.openmason.engine.rendering.sprite;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.ByteArrayOutputStream;
import java.io.IOException;

/**
 * Packs a {@link SpriteMesh} as an {@code .omo} ({@code co_sprite_mesh_write}): the mesh
 * soup as authored (4 corners per quad, face id = quad index), no parts (readers synthesize one root part), no
 * shading section (= every face flat), ONE material holding the sprite PNG, and a face mapping per quad pointing at
 * it whose region is the quad's UV bounds.
 *
 * <p>Authored UVs: the OMO format has no per-face "authored UVs" flag (the editor's
 * {@code FaceTextureMapping.authoredUVs} is not persisted). The editor decides on load
 * ({@code EditableModel.adoptAuthoredUVs}): a face with an explicit mapping (material id != 0 here) whose loaded
 * corner UVs are not the projection into its region keeps them as authored; a face whose UVs ARE that projection is
 * projected, which draws the same UVs. Either way the file's UVs are what the editor and
 * {@code EntityModelLoader} (which uses texCoords as authored) draw.
 */
public final class SpriteMeshOmo {

    /** The one material's id and image entry ({@code CO_SPRITE_MATERIAL*}). */
    public static final int MATERIAL_ID = 1;
    public static final String MATERIAL_IMAGE = "material_1.png";

    private SpriteMeshOmo() {
    }

    /** {@link #build(SpriteMesh, byte[], String, String)} with the OPAQUE render layer (the mesh is the cut-out). */
    public static byte[] build(SpriteMesh mesh, byte[] spritePng, String objectName) {
        return build(mesh, spritePng, objectName, "OPAQUE");
    }

    /**
     * The {@code .omo} bytes.
     *
     * @param spritePng   the sprite the mesh was built from, as PNG (the material image)
     * @param objectName  model / material name
     * @param renderLayer OPAQUE, CUTOUT or TRANSLUCENT
     */
    public static byte[] build(SpriteMesh mesh, byte[] spritePng, String objectName, String renderLayer) {
        return mesh.omo(spritePng, objectName, renderLayer);
    }

    /** ARGB pixels (row-major, top row first) as PNG bytes, for {@link #build}. */
    public static byte[] png(int[] argb, int width, int height) throws IOException {
        BufferedImage image = new BufferedImage(width, height, BufferedImage.TYPE_INT_ARGB);
        image.setRGB(0, 0, width, height, argb, 0, width);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        if (!ImageIO.write(image, "png", out)) throw new IOException("no PNG writer");
        return out.toByteArray();
    }
}
