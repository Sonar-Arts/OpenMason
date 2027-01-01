package com.openmason.engine.entity.model;

/**
 * A face of a model's part: a run of triangles with one material, whose UVs already span that material's picture.
 *
 * @param faceId     OMO face identifier
 * @param materialId material (and thus picture) this face uses
 * @param indexStart its first index in the model's index buffer
 * @param indexCount number of indices, three a triangle
 */
public record EntityFace(int faceId, int materialId, int indexStart, int indexCount) {
}
