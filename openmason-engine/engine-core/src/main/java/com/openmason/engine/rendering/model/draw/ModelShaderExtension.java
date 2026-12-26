package com.openmason.engine.rendering.model.draw;

/**
 * A host's additions to the {@link ModelRenderer} lit shader: how a game shades models its own way (a haze on a veiled
 * creature, a fog of its own) without forking it. {@code /shaders/model/lit.frag} names the hooks.
 *
 * @param defines           {@code #define} lines of the hooks {@code glsl} supplies ("" for none)
 * @param glsl              fragment-shader source: uniforms and the functions behind those hooks ("" for none)
 * @param shadowTextureUnit texture unit the CSM shadow sampler is assigned to (off unit 0 even while shadows are
 *                          disabled: sharing it with the 2D sampler is a GL error on strict drivers)
 */
public record ModelShaderExtension(String defines, String glsl, int shadowTextureUnit) {

    /** Texture unit the engine assigns the CSM sampler to unless a host says otherwise. */
    public static final int DEFAULT_SHADOW_TEXTURE_UNIT = 5;

    /** No extension. */
    public static final ModelShaderExtension NONE = new ModelShaderExtension("", "", DEFAULT_SHADOW_TEXTURE_UNIT);

    public ModelShaderExtension {
        defines = defines == null ? "" : defines;
        glsl = glsl == null ? "" : glsl;
        if (shadowTextureUnit <= 0) {
            throw new IllegalArgumentException("Shadow texture unit must not be 0: " + shadowTextureUnit);
        }
    }
}
