package com.openmason.engine.rendering.sprite;

/**
 * One sprite turning into another, texel by texel, as one mesh and one picture (native: {@code cenda/sprite_mesh.h},
 * TRANSITIONS; {@link SpriteMesher#transition}). The model pass draws it at any time 0 .. 1
 * ({@link com.openmason.engine.rendering.model.draw.ModelRenderer.Extras#transition}).
 *
 * @param mesh    everything either sprite has; sizes, UVs and texels are the canvas' both are centred on
 * @param picture ARGB, the canvas' width x three times its height: the first sprite, the second, the texels' timing
 */
public record SpriteTransition(SpriteMesh mesh, int[] picture) {
}
