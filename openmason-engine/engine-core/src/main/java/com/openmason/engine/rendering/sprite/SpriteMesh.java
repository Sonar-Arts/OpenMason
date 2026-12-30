package com.openmason.engine.rendering.sprite;

import com.openmason.engine.format.omo.CendaSpriteMesh;

import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;
import java.lang.ref.Reference;

/**
 * An extruded sprite mesh built by the native sprite mesher ({@link SpriteMesher}; rules in
 * {@code cenda/sprite_mesh.h}). Immutable: every accessor of an array returns a copy.
 *
 * <p>Quad {@code q} owns vertices {@code [4q, 4q+4)}, triangles {@code 2q} and {@code 2q+1} and face id {@code q}
 * (one face id = one simple polygon). Quads come FRONT (-Z: the model standard's front), BACK (+Z), then the walls
 * RIGHT (-X: the picture's right edge), LEFT (+X), TOP (+Y), BOTTOM (-Y). (Before 2026-12-04 FRONT faced +Z and RIGHT
 * +X; the direction values are unchanged.) UVs follow the OMO convention: {@code u = px / width}, {@code v = py / height}, v = 0 at the
 * top image row.
 *
 * <p>The mesh is native and goes with this object.
 */
public final class SpriteMesh {

    public static final int FRONT = 0;
    public static final int BACK = 1;
    public static final int RIGHT = 2;
    public static final int LEFT = 3;
    public static final int TOP = 4;
    public static final int BOTTOM = 5;

    private static final Cleaner CLEANER = Cleaner.create();

    private final MemorySegment mesh;
    private final CendaSpriteMesh.Info info;

    /** Takes over a {@code co_sprite_mesh}. */
    SpriteMesh(MemorySegment mesh) {
        this.mesh = mesh;
        CLEANER.register(this, () -> CendaSpriteMesh.destroy(mesh));
        info = CendaSpriteMesh.info(mesh);
    }

    /** Sprite width in texels. */
    public int width() {
        return info.width();
    }

    /** Sprite height in texels. */
    public int height() {
        return info.height();
    }

    /** Pixels at or above the alpha threshold. */
    public int opaquePixels() {
        return info.opaquePixels();
    }

    public int quadCount() {
        int n = 0;
        for (int quads : info.directionQuads()) n += quads;
        return n;
    }

    public int vertexCount() {
        return 4 * quadCount();
    }

    public int triangleCount() {
        return 2 * quadCount();
    }

    public boolean isEmpty() {
        return quadCount() == 0;
    }

    /** Quads facing {@code direction} ({@link #FRONT} .. {@link #BOTTOM}). */
    public int quadCount(int direction) {
        return info.directionQuads()[direction];
    }

    /** xyz per vertex. */
    public float[] positions() {
        return floats(CendaSpriteMesh.A_POSITIONS);
    }

    /** uv per vertex. */
    public float[] uvs() {
        return floats(CendaSpriteMesh.A_UVS);
    }

    /** The quad's unit normal on each of its vertices. */
    public float[] normals() {
        return floats(CendaSpriteMesh.A_NORMALS);
    }

    /** Three per triangle. */
    public int[] indices() {
        return ints(CendaSpriteMesh.A_INDICES);
    }

    /** Face id (= quad index) per triangle. */
    public int[] triangleFaceIds() {
        return ints(CendaSpriteMesh.A_TRI_FACE_IDS);
    }

    /** {@link #FRONT} .. {@link #BOTTOM} per quad. */
    public int[] quadDirections() {
        return ints(CendaSpriteMesh.A_QUAD_DIRS);
    }

    /** Per quad the texel rectangle it samples: x0, y0, x1, y1 (half open, image coordinates). */
    public int[] quadTexels() {
        return ints(CendaSpriteMesh.A_QUAD_TEXELS);
    }

    /** The picture that goes with a {@link SpriteTransition}; empty for a mesh of one sprite. */
    int[] picture() {
        return ints(CendaSpriteMesh.A_PICTURE);
    }

    /** Min corner of every vertex (zeros when empty). */
    public float[] boundsMin() {
        return info.boundsMin().clone();
    }

    /** Max corner of every vertex (zeros when empty). */
    public float[] boundsMax() {
        return info.boundsMax().clone();
    }

    /** {@link SpriteMeshOmo#build}. */
    byte[] omo(byte[] png, String name, String renderLayer) {
        try {
            return CendaSpriteMesh.write(mesh, name, renderLayer, png);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    private float[] floats(int which) {
        try {
            return CendaSpriteMesh.floats(mesh, which);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    private int[] ints(int which) {
        try {
            return CendaSpriteMesh.ints(mesh, which);
        } finally {
            Reference.reachabilityFence(this);
        }
    }
}
