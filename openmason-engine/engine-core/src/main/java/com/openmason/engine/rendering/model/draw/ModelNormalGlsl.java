package com.openmason.engine.rendering.model.draw;

/**
 * GLSL of model normals (OpenMason #169), shared by every lit model shader (the engine's {@link ModelRenderer} and
 * hosts' own entity shaders).
 *
 * <p>Per vertex, attribute {@link #NORMAL_LOCATION} holds an octahedral snorm16 pair (an INTEGER attribute,
 * {@code ivec2}; {@code model_shading.h}'s {@code octDecode}). The pair {@link #FLAT} {@code (-32768, -32768)}, which
 * the encoder never writes, marks a FLAT-shaded corner: such corners are lit with the exact face normal of the drawn
 * (posed, skinned) triangle from screen-space derivatives, as every model was before #169 - so flat faces stay exactly
 * flat even when skinning bends them (Blender recomputes normals after deforming, too). A mesh without a normal buffer
 * ({@code u_hasNormals} false) is flat everywhere.
 *
 * <p>Vertex stage: splice {@link #VERTEX} (after {@link ModelSkinGlsl#VERTEX}) and write the two varyings
 * {@code vNormal} / {@code vSmooth}:
 * <pre>
 *   mat4 skin = skinMatrix();
 *   vec4 worldPos = model * skinPosition(skin, aPos);
 *   vSmooth = modelNormalSmooth();
 *   vNormal = modelWorldNormal(model, skin);
 * </pre>
 * Fragment stage: splice {@link #FRAGMENT} and light with {@code modelShadingNormal(vNormal, vSmooth, worldPos)}
 * (normalized, on the side of the drawn triangle that faces the viewer; double-sided as before).
 */
public final class ModelNormalGlsl {

    private ModelNormalGlsl() {
    }

    /** Vertex attribute location of the octahedral normal (2 x int16, integer attribute). */
    public static final int NORMAL_LOCATION = 4;

    /** The value of both components of a flat-shaded corner's normal (never written by the oct encoder). */
    public static final short FLAT = Short.MIN_VALUE;

    /**
     * Texture units of the skinned normal rings (OpenMason #180, {@link ModelGpuMesh#bindSkinInfluences} binds them):
     * the per-vertex ring ranges, the ring data, the rest positions and the per-vertex skin ranges - above the morph
     * units (33-35). Vertex-stage samplers in a lit model shader: palette, influences, 3 morph, these 4 = 9 (GL 3.3
     * guarantees 16).
     */
    public static final int RING_RANGES_UNIT = 36;
    public static final int RING_DATA_UNIT = 37;
    public static final int REST_POSITIONS_UNIT = 38;
    public static final int SKIN_RANGES_UNIT = 39;
    /** Most ring neighbours a vertex reads (rig.h CR_RING_MAX_NEIGHBORS). */
    public static final int RING_MAX_NEIGHBORS = 16;

    /**
     * Points a lit program's ring samplers at their units and switches the rings off ({@link #beginRings} turns them
     * on per draw). Uniforms a program lacks are skipped.
     */
    public static void bindSamplerUnits(com.openmason.engine.rendering.shaders.ShaderProgram program) {
        program.setInt("u_ringRanges", RING_RANGES_UNIT);
        program.setInt("u_ringData", RING_DATA_UNIT);
        program.setInt("u_restPositions", REST_POSITIONS_UNIT);
        program.setInt("u_skinRanges", SKIN_RANGES_UNIT);
        program.setBool("u_ringNormals", false);
    }

    /** A skinned draw of {@code mesh}: ring normals on when it carries rings (bind its skin first). */
    public static void beginRings(com.openmason.engine.rendering.shaders.ShaderProgram program, ModelGpuMesh mesh) {
        program.setBool("u_ringNormals", mesh != null && mesh.hasNormalRings());
    }

    /** After the skinned draws: rings off and their textures unbound (active unit 0 after). */
    public static void endRings(com.openmason.engine.rendering.shaders.ShaderProgram program) {
        program.setBool("u_ringNormals", false);
        ModelGpuMesh.unbindNormalRings();
    }

    /** Vertex stage: attribute, {@code u_hasNormals}, {@code octDecode}, {@code modelNormalSmooth}, {@code modelWorldNormal}. */
    public static final String VERTEX = """
            layout (location = 4) in ivec2 aNormalOct;
            uniform bool u_hasNormals;
            out vec3 vNormal;
            out float vSmooth;

            vec3 octDecode(ivec2 o) {
                vec2 f = max(vec2(o) / 32767.0, vec2(-1.0));
                vec3 n = vec3(f, 1.0 - abs(f.x) - abs(f.y));
                float t = max(-n.z, 0.0);
                n.x += n.x >= 0.0 ? -t : t;
                n.y += n.y >= 0.0 ? -t : t;
                return normalize(n);
            }

            // 1 when this corner carries its own (smooth or custom) normal, 0 = flat (face normal).
            float modelNormalSmooth() {
                return (u_hasNormals && !(aNormalOct.x == -32768 && aNormalOct.y == -32768)) ? 1.0 : 0.0;
            }

            // Skinned normal rings (OpenMason #180): a vertex whose neighbours are skinned differently gets the normal of
            // the skinned SURFACE - its one-ring is skinned too, and the corner normal turned from the ring's rest normal
            // to its posed one (custom normals keep their offsets). rig.h cr_skin_normal_rings documents the data.
            uniform bool u_ringNormals;
            uniform usamplerBuffer u_ringRanges;
            uniform usamplerBuffer u_ringData;
            uniform samplerBuffer u_restPositions;
            uniform usamplerBuffer u_skinRanges;
            const int RING_MAX = 16;

            // Any vertex's blended skin matrix (its range read by index, unlike skinMatrix()).
            mat4 ringSkinMatrixOf(int v) {
                uvec2 r = texelFetch(u_skinRanges, v).xy;
                if (r.y == 0u) return mat4(1.0);
                mat4 m = mat4(0.0);
                for (int k = 0; k < int(r.y); k++) {
                    uvec2 inf = texelFetch(u_skinInfluences, int(r.x) + k).xy;
                    m += (float(inf.y) / 65535.0) * skinJointMatrix(inf.x);
                }
                return m;
            }

            // v turned by the rotation that takes unit a onto unit b.
            vec3 ringTurn(vec3 a, vec3 b, vec3 v) {
                float d = dot(a, b);
                if (d < -0.9999) {
                    vec3 axis = normalize(abs(a.x) < 0.9 ? cross(a, vec3(1.0, 0.0, 0.0)) : cross(a, vec3(0.0, 1.0, 0.0)));
                    return 2.0 * dot(axis, v) * axis - v;
                }
                vec3 c = cross(a, b);
                return v + cross(c, v) + cross(c, cross(c, v)) / (1.0 + d);
            }

            // True (and the turned normal) when this vertex has a ring and both ring normals are defined.
            bool ringNormal(mat4 skin, vec3 n, out vec3 result) {
                result = n;
                if (!u_ringNormals || !u_skinned) return false;
                uvec2 rr = texelFetch(u_ringRanges, gl_VertexID).xy;
                int nb = min(int(rr.y & 255u), RING_MAX);
                int nt = int(rr.y >> 8u);
                if (nt == 0) return false;
                int off = int(rr.x);
                vec3 p0 = texelFetch(u_restPositions, gl_VertexID).xyz;
                vec3 q0 = (skin * vec4(p0, 1.0)).xyz;
                vec3 restEdge[RING_MAX];
                vec3 posedEdge[RING_MAX];
                for (int i = 0; i < nb; i++) {
                    int v = int(texelFetch(u_ringData, off + i).x);
                    vec3 p = texelFetch(u_restPositions, v).xyz;
                    restEdge[i] = p - p0;
                    posedEdge[i] = (ringSkinMatrixOf(v) * vec4(p, 1.0)).xyz - q0;
                }
                vec3 n0 = vec3(0.0);
                vec3 n1 = vec3(0.0);
                for (int t = 0; t < nt; t++) {
                    uint pr = texelFetch(u_ringData, off + nb + t).x;
                    int a = min(int(pr & 65535u), RING_MAX - 1);
                    int b = min(int(pr >> 16u), RING_MAX - 1);
                    n0 += cross(restEdge[a], restEdge[b]);
                    n1 += cross(posedEdge[a], posedEdge[b]);
                }
                if (dot(n0, n0) < 1e-24 || dot(n1, n1) < 1e-24) return false;
                result = ringTurn(normalize(n0), normalize(n1), n);
                return true;
            }

            // The corner normal in world space: morphed (shape keys, before skinning), skinned - by the skinned surface's
            // ring where the vertex has one, else by the blended matrix's inverse transpose (exact for a patch that moves
            // with one matrix; its plain mat3 where it is degenerate) - then the normal matrix of `model` (inverse
            // transpose: part matrices may scale non-uniformly). Zero for a flat corner.
            vec3 modelWorldNormal(mat4 model, mat4 skin) {
                if (modelNormalSmooth() < 0.5) return vec3(0.0);
                vec3 rest = morphNormal(octDecode(aNormalOct));
                vec3 n;
                if (!ringNormal(skin, rest, n)) {
                    mat3 s = mat3(skin);
                    n = abs(determinant(s)) > 1e-8 ? transpose(inverse(s)) * rest : s * rest;
                }
                return transpose(inverse(mat3(model))) * n;
            }
            """;

    /** Fragment stage: the varyings and {@code modelShadingNormal(vNormal, vSmooth, worldPos)}. */
    public static final String FRAGMENT = """
            in vec3 vNormal;
            in float vSmooth;

            // The lighting normal: the interpolated corner normal on smooth corners, the drawn triangle's face normal
            // on flat ones; always on the side of the triangle the viewer sees (models draw double-sided).
            vec3 modelShadingNormal(vec3 normal, float smoothShade, vec3 worldPos) {
                vec3 face = cross(dFdx(worldPos), dFdy(worldPos));
                if (smoothShade < 0.5) return normalize(face);
                vec3 n = normalize(normal);
                return dot(n, face) < 0.0 ? -n : n;
            }
            """;
}
