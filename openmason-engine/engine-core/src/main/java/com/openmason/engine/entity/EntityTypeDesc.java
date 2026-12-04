package com.openmason.engine.entity;

/**
 * An entity type as the game describes it to the engine ({@code ce_type_desc} + model id). A
 * spawned entity's body starts from these sizes; renderers, collision and replication can read the
 * type generically instead of asking the game.
 *
 * <p>There is no per-type model yaw offset ({@code CE_ABI_VERSION} 3): every model faces -Z, the
 * Open Mason standard ({@link com.openmason.engine.model.ModelFacing}), so a body's yaw turns that
 * front onto the way the entity faces.
 *
 * @param width     body size on x
 * @param height    body height above the entity position
 * @param length    body size on z
 * @param legHeight legs below the position: the body box starts at {@code y - legHeight}
 * @param flags     game-defined bits
 * @param modelId   the model asset id, or null when the type has no model
 */
public record EntityTypeDesc(float width, float height, float length, float legHeight,
                             int flags, String modelId) {
}
