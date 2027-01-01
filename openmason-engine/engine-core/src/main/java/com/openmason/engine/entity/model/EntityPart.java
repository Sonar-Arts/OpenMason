package com.openmason.engine.entity.model;

import org.joml.Vector3f;

/**
 * A named, animatable part of a model: one joint of its rig, with the faces {@link EntityGeometry#faces} lists. Its rest transform
 * is the pose authored in the OMO; a clip that drives the part replaces it (keyframes are absolute).
 *
 * @param id         OMO part UUID, what clips key on
 * @param name       human-readable name, their second choice
 * @param restOrigin transform pivot in part-local space
 * @param restPos    rest translation in the parent's frame
 * @param restRot    rest Euler rotation (degrees)
 * @param restScale  rest scale
 * @param visible    false when its author hid it ({@code CR_JOINT_HIDDEN} on the rig, what appearance starts from)
 */
public record EntityPart(String id, String name, Vector3f restOrigin, Vector3f restPos, Vector3f restRot, Vector3f restScale,
                         boolean visible) {
}
