package com.openmason.engine.rendering.volume;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

import java.util.List;

/**
 * The GLSL a volumetrics pass is built from ({@code cx_volume_sources}): the engine's four stages plus the host's
 * medium. The native side splices the module into the stages and links them; this record only gathers the text,
 * with every {@code #include} already resolved. GL-free.
 *
 * <p>The module's contract is the head of {@code /shaders/volume/volume_common.glsl}: how dense the medium is at a
 * point, how a lit sample looks, and any layers of its own. {@link #sample()} is the engine's own module.</p>
 *
 * @param module         the medium (march and light bake)
 * @param entryModule    its {@code volEntry} alone (temporal and composite stages)
 * @param variantDefines GLSL lines per march variant (1 to 4 entries; an empty string for none)
 * @param lightDefines   GLSL lines for the light bake ("" for none)
 */
public record VolumeSources(String module, String entryModule, List<String> variantDefines, String lightDefines) {

    public static final String VERTEX = "/shaders/postfx/fullscreen.vert";
    public static final String MARCH = "/shaders/volume/volume_march.frag";
    public static final String LIGHT_BAKE = "/shaders/volume/volume_light_bake.frag";
    public static final String TEMPORAL = "/shaders/volume/volume_temporal.frag";
    public static final String COMPOSITE = "/shaders/volume/volume_composite.frag";
    /** The engine's sample module: puffs on a lattice. */
    public static final String SAMPLE_MODULE = "/shaders/volume/volume_module_default.glsl";
    /** {@code volEntry} for a medium that is its slab alone. */
    public static final String DEFAULT_ENTRY = "/shaders/volume/volume_entry_default.glsl";
    /** {@code CX_VOLUME_MAX_VARIANTS}. */
    public static final int MAX_VARIANTS = 4;

    public VolumeSources {
        if (module == null || entryModule == null) throw new IllegalArgumentException("a module is missing");
        variantDefines = List.copyOf(variantDefines);
        if (variantDefines.isEmpty() || variantDefines.size() > MAX_VARIANTS) {
            throw new IllegalArgumentException("1.." + MAX_VARIANTS + " march variants, not " + variantDefines.size());
        }
        if (lightDefines == null) lightDefines = "";
    }

    /** The engine's sample medium, one variant. */
    public static VolumeSources sample() {
        return new VolumeSources(ShaderResourceLoader.load(SAMPLE_MODULE), ShaderResourceLoader.load(DEFAULT_ENTRY),
            List.of(""), "");
    }

    /** An engine stage's text, includes resolved. */
    public static String stage(String path) {
        return ShaderResourceLoader.load(path);
    }
}
