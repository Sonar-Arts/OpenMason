package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

/**
 * GLSL of the {@link ModelRenderer} passes ({@code /shaders/model/}), a host's {@link ModelShaderExtension} spliced into
 * the lit fragment stage. GL-free: tests read the source without a context.
 */
public final class ModelShaderSource {

    private static final String DEFINES = "//@HOST_DEFINES\n", MODULE = "//@HOST\n";

    private ModelShaderSource() {
    }

    public static final String LIT_VERTEX = ShaderResourceLoader.load("/shaders/model/lit.vert");
    /** The flat-colour and wireframe passes. */
    public static final String FLAT_VERTEX = ShaderResourceLoader.load("/shaders/model/flat.vert");
    public static final String FLAT_FRAGMENT = ShaderResourceLoader.load("/shaders/model/flat.frag");
    private static final String LIT_FRAGMENT = ShaderResourceLoader.load("/shaders/model/lit.frag");

    /** Fragment stage of the lit pass with {@code extension} spliced in. */
    public static String litFragment(ModelShaderExtension extension) {
        return LIT_FRAGMENT.replace(DEFINES, extension.defines()).replace(MODULE, extension.glsl());
    }
}
