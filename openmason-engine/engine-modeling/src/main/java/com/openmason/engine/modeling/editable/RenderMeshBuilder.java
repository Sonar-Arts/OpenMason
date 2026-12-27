package com.openmason.engine.modeling.editable;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.topology.MeshTopology;
import com.openmason.engine.modeling.uv.FaceTextureManager;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Derives the render mesh of an {@link EditableMesh}: one corner per loop vertex of each face (so every face has its own
 * UVs), projected into the face's rectangle of its texture unless its authored UVs apply, and triangles. All native
 * ({@code cenda/model_mesh.h}); a model derives its own mesh with every edit, this is for a mesh by itself.
 */
public final class RenderMeshBuilder {

    private static final Logger logger = LoggerFactory.getLogger(RenderMeshBuilder.class);

    private static final int TRI_FALLBACK_FLAGS = CendaMesh.FACE_TRI_DEGENERATE_NORMAL
            | CendaMesh.FACE_TRI_ZERO_AREA | CendaMesh.FACE_TRI_NO_EAR;

    private RenderMeshBuilder() {
        // Static utility — no instantiation
    }

    /** @param textures each face's texture rectangle; a face without one gets the whole texture. Null = all of them */
    public static RenderMesh build(EditableMesh mesh, FaceTextureManager textures) {
        try (CendaMesh m = derive(mesh, textures, CendaMesh.STAGE_RENDER)) {
            return renderMeshOf(m);
        }
    }

    /** A mesh with its render mesh and topology (null without faces). */
    public record Derivation(RenderMesh renderMesh, MeshTopology topology) {
    }

    /** {@link #build} and the topology. */
    public static Derivation derive(EditableMesh mesh, FaceTextureManager textures) {
        return derivationOf(derive(mesh, textures, CendaMesh.STAGE_RENDER | CendaMesh.STAGE_TOPOLOGY));
    }

    private static CendaMesh derive(EditableMesh mesh, FaceTextureManager textures, int stages) {
        NativeModel with = textures != null ? textures.nativeModel() : null;
        CendaMesh m = mesh.nativeModel().deriveWith(with, stages);
        logTriangulationFallbacks(m);
        return m;
    }

    /** The Java copies of a derived mesh. */
    public static Derivation derivationOf(CendaMesh m) {
        return new Derivation(renderMeshOf(m), MeshTopology.of(m));
    }

    private static RenderMesh renderMeshOf(CendaMesh m) {
        return new RenderMesh(
            m.floats(CendaMesh.A_CORNER_POSITIONS),
            m.floats(CendaMesh.A_CORNER_UVS),
            m.ints(CendaMesh.A_TRI_INDICES),
            m.ints(CendaMesh.A_TRI_FACE_IDS),
            m.ints(CendaMesh.A_LOOP_VERTICES),
            m.csr(CendaMesh.A_VERTEX_CORNER_OFFSETS, CendaMesh.A_VERTEX_CORNERS));
    }

    /** Warns about each face that could only be cut as a fan. */
    public static void logTriangulationFallbacks(CendaMesh m) {
        if (!logger.isWarnEnabled()) {
            return;
        }
        int[] flags = m.ints(CendaMesh.A_FACE_FLAGS);
        int[] offsets = null;
        int[] faceIds = null;
        for (int f = 0; f < flags.length; f++) {
            if ((flags[f] & TRI_FALLBACK_FLAGS) != 0) {
                if (offsets == null) {
                    offsets = m.ints(CendaMesh.A_LOOP_OFFSETS);
                    faceIds = m.ints(CendaMesh.A_FACE_IDS);
                }
                PolygonTriangulator.logFallback(flags[f] & TRI_FALLBACK_FLAGS, offsets[f + 1] - offsets[f],
                    faceIds[f]);
            }
        }
    }
}
