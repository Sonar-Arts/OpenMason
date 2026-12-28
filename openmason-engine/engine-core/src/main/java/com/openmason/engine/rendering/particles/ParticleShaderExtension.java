package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.lang.foreign.MemorySegment;

/**
 * Host-supplied GLSL for the particle shader — how a game adds what the engine doesn't manage (sky light,
 * torch point lights, regional weather fog…) without forking the shader. Mirrors {@code ModelShaderExtension}
 * for models.
 *
 * <p>{@link #glsl} is spliced into the <b>vertex</b> shader: both hooks run per quad corner, four times per
 * particle, never per fragment. It may declare its own uniforms (set them through {@link ParticleFrame#uniforms})
 * and read the engine uniforms {@code u_ambient}, {@code u_camPos}, {@code u_fogDensity} and {@code u_fogColor}.
 * It defines the hooks it declares; the engine supplies defaults for the others:
 * <pre>
 *   // definesLight: light multiplier for a NON-emissive particle centred at renderPos (render space).
 *   // Default: vec3(u_ambient).
 *   vec3 particleLight(vec3 renderPos);
 *
 *   // definesColor: the particle's final colour, for EVERY particle (emissive ones too), after lighting and the
 *   // engine's exponential fog. Premultiplied in and out: rgb is already x coverage, and a = coverage x
 *   // (1 - additive) - so an additive particle has a = 0 and should fade, not be covered, e.g. a fog blend is
 *   // rgb = mix(rgb, fogColor * a, f). Default: returns color unchanged.
 *   vec4 particleColor(vec4 color, vec3 renderPos);
 * </pre>
 * A host that applies its own fog in {@code particleColor} usually sets {@link ParticleFrame#fogDensity} to 0.
 *
 * @param glsl         vertex-shader source defining the declared hooks ("" with no hooks = {@link #NONE})
 * @param definesLight {@code glsl} defines {@code particleLight}
 * @param definesColor {@code glsl} defines {@code particleColor}
 */
public record ParticleShaderExtension(String glsl, boolean definesLight, boolean definesColor) {

    /** No extension: ambient lighting, the engine fog only. */
    public static final ParticleShaderExtension NONE = new ParticleShaderExtension("", false, false);

    private static final int LIGHT = 1, COLOR = 2;

    public ParticleShaderExtension(String glsl, boolean definesLight, boolean definesColor) {
        this.glsl = glsl == null ? "" : glsl;
        this.definesLight = definesLight;
        this.definesColor = definesColor;
        source(null); // refuses GLSL and declarations that do not match
    }

    /** Lighting only ({@code glsl} defines {@code particleLight}); "" = {@link #NONE}. Kept for existing hosts. */
    public ParticleShaderExtension(String glsl) {
        this(glsl, glsl != null && !glsl.isBlank(), false);
    }

    /** {@code glsl} defines {@code particleLight}. */
    public static ParticleShaderExtension lighting(String glsl) {
        return new ParticleShaderExtension(glsl, true, false);
    }

    /** {@code glsl} defines {@code particleColor} (fog, tint, grading). */
    public static ParticleShaderExtension coloring(String glsl) {
        return new ParticleShaderExtension(glsl, false, true);
    }

    /** {@code glsl} defines the hooks flagged. */
    public static ParticleShaderExtension of(String glsl, boolean definesLight, boolean definesColor) {
        return new ParticleShaderExtension(glsl, definesLight, definesColor);
    }

    public boolean hasGlsl() {
        return !glsl.isBlank();
    }

    /**
     * {@code vertexShader} with the host GLSL and the engine's defaults for undeclared hooks at its hook marker; null =
     * only those.
     */
    String source(String vertexShader) {
        return ParticleApi.text(ParticleApi.take(arena -> {
            MemorySegment vertex = vertexShader == null ? MemorySegment.NULL : arena.allocateFrom(vertexShader);
            MemorySegment hooks = arena.allocateFrom(glsl);
            int flags = (definesLight ? LIGHT : 0) | (definesColor ? COLOR : 0);
            return (MemorySegment) ParticleApi.VERTEX_SOURCE.invokeExact(vertex, hooks, flags);
        }));
    }
}
