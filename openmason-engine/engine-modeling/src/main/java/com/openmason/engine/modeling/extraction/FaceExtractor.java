package com.openmason.engine.modeling.extraction;

import com.openmason.engine.modeling.core.NativeModel;

import java.util.Arrays;

/** The outline of every face of a model, for overlays and face-by-face work. */
public final class FaceExtractor {

    private FaceExtractor() {
    }

    /**
     * Structured result from face extraction, containing per-face topology info.
     *
     * @param positions    All vertex positions, packed sequentially (3 floats per vertex)
     * @param faceOffsets  Float offset into positions[] for each face (length = faceCount + 1).
     *                     Face i spans positions[faceOffsets[i]] to positions[faceOffsets[i+1]].
     * @param verticesPerFace Vertex count per face
     * @param faceCount    Face ids are below this; a gap has no vertices
     */
    public record FaceExtractionResult(
        float[] positions,
        int[] faceOffsets,
        int[] verticesPerFace,
        int faceCount
    ) {}

    /** @return the outlines, or null when the model has no faces */
    public static FaceExtractionResult extractFaceData(NativeModel model) {
        float[] positions = model.faceOutlines();
        if (positions == null) return null;
        int[] r = model.results(); // offsets and the end, then counts
        int bound = (r.length - 1) / 2;
        return new FaceExtractionResult(positions, Arrays.copyOf(r, bound + 1), Arrays.copyOfRange(r, bound + 1, r.length),
            bound);
    }
}
