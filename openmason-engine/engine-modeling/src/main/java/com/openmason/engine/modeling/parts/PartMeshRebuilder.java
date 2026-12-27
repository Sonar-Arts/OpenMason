package com.openmason.engine.modeling.parts;

import java.util.Map;

/** The data of baking parts into one mesh. The baking is native ({@code med_parts_bake} in {@code mason/model_edit.h}). */
public final class PartMeshRebuilder {

    private PartMeshRebuilder() {
    }

    /**
     * Raw geometry data for a single part.
     *
     * @param vertices         Vertex positions (x, y, z interleaved)
     * @param texCoords        Texture coordinates (u, v interleaved)
     * @param indices          Index array
     * @param triangleToFaceId Triangle-to-face mapping
     * @param vertexCount      Number of vertices
     * @param indexCount       Number of indices
     * @param faceCount        Number of logical faces
     */
    public record PartGeometry(
            float[] vertices,
            float[] texCoords,
            int[] indices,
            int[] triangleToFaceId,
            int vertexCount,
            int indexCount,
            int faceCount
    ) {
        /**
         * Create PartGeometry from raw arrays with auto-computed counts.
         */
        public static PartGeometry of(float[] vertices, float[] texCoords, int[] indices,
                                       int[] triangleToFaceId) {
            int vertexCount = vertices != null ? vertices.length / 3 : 0;
            int indexCount = indices != null ? indices.length : 0;

            // Compute face count from triangle-to-face mapping
            int faceCount = 0;
            if (triangleToFaceId != null) {
                for (int faceId : triangleToFaceId) {
                    faceCount = Math.max(faceCount, faceId + 1);
                }
            }

            return new PartGeometry(vertices, texCoords, indices, triangleToFaceId,
                    vertexCount, indexCount, faceCount);
        }
    }

    /**
     * Result of a combined mesh rebuild.
     *
     * @param combinedVertices   All vertices concatenated
     * @param combinedTexCoords  All texture coords concatenated
     * @param combinedIndices    All indices concatenated (offset per part)
     * @param triangleToFaceId   Triangle-to-face mapping (offset per part)
     * @param partRanges         Map of partId → MeshRange in the combined buffer
     * @param faceIdRemap        Map of old face ID → new face ID (empty if no shift occurred);
     *                           {@link #DROPPED_FACE} = the face is gone (its part was removed)
     */
    public record RebuildResult(
            float[] combinedVertices,
            float[] combinedTexCoords,
            int[] combinedIndices,
            int[] triangleToFaceId,
            Map<String, MeshRange> partRanges,
            Map<Integer, Integer> faceIdRemap
    ) {
        /** A {@link #faceIdRemap} value: the old face no longer exists, its texture mapping must go. */
        public static final int DROPPED_FACE = -1;

        /**
         * Create an empty result (no parts).
         */
        public static RebuildResult empty() {
            return new RebuildResult(
                    new float[0], new float[0],
                    new int[0], new int[0],
                    Map.of(), Map.of()
            );
        }

        /**
         * Get total vertex count across all parts.
         */
        public int totalVertexCount() {
            return combinedVertices != null ? combinedVertices.length / 3 : 0;
        }

        /**
         * Get total index count across all parts.
         */
        public int totalIndexCount() {
            return combinedIndices != null ? combinedIndices.length : 0;
        }
    }
}
