package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.abi.ModelDrawAbi;
import com.openmason.engine.abi.ModelDrawAbi.mmd_draw;
import com.openmason.engine.abi.ModelDrawAbi.mmd_material;
import com.openmason.engine.abi.ModelDrawAbi.mmd_view;
import com.openmason.engine.rendering.debug.DebugDraw;
import com.openmason.engine.rendering.debug.DebugStyle;
import com.openmason.engine.rendering.lighting.MasonLights;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shadow.ShadowUniforms;
import com.openmason.engine.rig.JointPalette;
import org.joml.Matrix4f;
import org.joml.Matrix4fc;
import org.joml.Vector3dc;
import org.joml.Vector3fc;
import org.joml.Vector4fc;
import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.GL20;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.Objects;
import java.util.function.Consumer;

import static com.openmason.engine.rendering.model.draw.ModelDraw.*;

/**
 * The engine's model pass ({@code mmd_pass}, OpenMason #184): one draw path for every model, animated entities in a game
 * and editable models in the Open Mason viewport, so that a model looks the same in both.
 *
 * <p>A draw takes a {@link ModelGpuMesh}, its {@link ModelDrawPlan}, the {@link MaterialTextures}, the pose as a native
 * rig's {@link JointPalette} (a mesh without a skin has a joint for each part) and a {@link ModelLighting}:
 * <ul>
 *   <li>{@link #drawLit}: textured, lit by the key light with its cascaded shadows and the frame's point lights, in its
 *       fog; a host shades on through a {@link ModelShaderExtension};</li>
 *   <li>{@link #drawInstances}: many of one model, in one draw call a material;</li>
 *   <li>{@link #drawFlat}: one solid colour, depth-tested;</li>
 *   <li>{@link #wireframe}: its edges, among the frame's debug shapes ({@link DebugDraw}).</li>
 * </ul>
 * A draw puts back the GL state it touches. Needs a GL context.
 */
public final class ModelRenderer {

    private static final Logger logger = LoggerFactory.getLogger(ModelRenderer.class);

    /** The texture unit the joints are read from, for passes that bind it themselves. */
    public static final int JOINTS_UNIT = ModelDrawAbi.MMD_UNIT_JOINTS;

    private static final int TRANSLUCENT = ModelDrawAbi.MMD_TRANSLUCENT, TRANSITION = ModelDrawAbi.MMD_TRANSITION;
    private static final int MATERIAL_BYTES = (int) mmd_material.BYTES;

    /**
     * What a lit draw may add to a pose.
     *
     * @param base        applied after the joints, or null when they are in render space already
     * @param appearance  hidden parts and groups, dyes, shape-key weights; null = the plain model
     * @param looks       four numbers a part for the host's shading hooks ({@code u_partLook}); null = (1, 0, 0, 0) each
     * @param translucent blended over what is there, without depth writes
     * @param transition  0 .. 1: how far the model, one of a sprite transition
     *                    ({@link com.openmason.engine.rendering.sprite.SpriteTransition}), has turned; {@link #PLAIN} for
     *                    any other
     */
    public record Extras(Matrix4fc base, ModelAppearance appearance, float[] looks, boolean translucent, float transition) {
        public static final float PLAIN = -1f;
        public static final Extras NONE = new Extras(null, null, null, false);

        public Extras(Matrix4fc base, ModelAppearance appearance, float[] looks, boolean translucent) {
            this(base, appearance, looks, translucent, PLAIN);
        }
    }

    private final ModelShaderExtension extension;
    private final Arena arena = Arena.ofShared();
    private final MemorySegment view = arena.allocate(160, 4);
    private final MemorySegment draw = arena.allocate(104, 8);
    private final MemorySegment base = arena.allocate(F32, 16);
    private final MemorySegment light = arena.allocate(F32, 2);
    private final MemorySegment color = arena.allocate(F32, 4);
    /** Weights, looks and part bits of a draw, then its materials. */
    private Arena listsArena = Arena.ofShared();
    private MemorySegment lists = listsArena.allocate(4096, 8);
    private MemorySegment pass;
    private ShaderProgram litShader;
    private boolean initialized;
    private boolean shadowsOff;

    public ModelRenderer() {
        this(ModelShaderExtension.NONE);
    }

    public ModelRenderer(ModelShaderExtension extension) {
        this.extension = Objects.requireNonNull(extension, "extension");
    }

    /** Compiles the shaders. Must run on the GL thread; safe to call twice. A failure is logged, and nothing draws. */
    public void initialize() {
        if (initialized) return;
        requireGl();
        try (Arena once = Arena.ofConfined()) {
            MemorySegment desc = once.allocate(ADDR, 4);
            desc.setAtIndex(ADDR, 0, once.allocateFrom(ModelShaderSource.LIT_VERTEX));
            desc.setAtIndex(ADDR, 1, once.allocateFrom(ModelShaderSource.litFragment(extension)));
            desc.setAtIndex(ADDR, 2, once.allocateFrom(ModelShaderSource.FLAT_VERTEX));
            desc.setAtIndex(ADDR, 3, once.allocateFrom(ModelShaderSource.FLAT_FRAGMENT));
            MemorySegment made = ModelDrawAbi.mmd_pass_create(desc);
            if (made.equals(MemorySegment.NULL)) {
                logger.error("Failed to create the model shaders: {}", lastError());
            } else {
                pass = made;
                litShader = ShaderProgram.adopt(ModelDrawAbi.mmd_pass_program(made));
                int before = GL11.glGetInteger(GL20.GL_CURRENT_PROGRAM);
                litShader.bind();
                MasonLights.Block.shared().attach(litShader.getProgramId());
                ShadowUniforms.applyDisabled(litShader, extension.shadowTextureUnit());
                shadowsOff = true;
                GL20.glUseProgram(before);
            }
        }
        initialized = true;
    }

    public boolean isInitialized() {
        return initialized;
    }

    /** The lit-pass program, for the uniforms of a host's extension; null when it did not build. */
    public ShaderProgram litShader() {
        return litShader;
    }

    /** The native pass ({@code mmd_pass}), for engine code that draws through it; null when it did not build. */
    public MemorySegment pointer() {
        return pass;
    }

    /** The shader extension this renderer was compiled with. */
    public ModelShaderExtension extension() {
        return extension;
    }

    // ---- lit ----

    /** {@link #drawLit(ModelGpuMesh, ModelDrawPlan, MaterialTextures, JointPalette, Matrix4f, Matrix4f, ModelLighting,
     *  Consumer, Extras)} of the plain model. */
    public void drawLit(ModelGpuMesh mesh, ModelDrawPlan plan, MaterialTextures textures, JointPalette palette,
                        Matrix4f view, Matrix4f projection, ModelLighting lighting, Consumer<ShaderProgram> stateHook) {
        drawLit(mesh, plan, textures, palette, view, projection, lighting, stateHook, Extras.NONE);
    }

    /** .. with an appearance (null = the plain model). */
    public void drawLit(ModelGpuMesh mesh, ModelDrawPlan plan, MaterialTextures textures, JointPalette palette,
                        Matrix4f view, Matrix4f projection, ModelLighting lighting, Consumer<ShaderProgram> stateHook,
                        ModelAppearance appearance) {
        drawLit(mesh, plan, textures, palette, view, projection, lighting, stateHook,
            appearance == null ? Extras.NONE : new Extras(null, appearance, null, false));
    }

    /**
     * Lit pass.
     *
     * @param stateHook sets the host's uniforms on the bound lit shader (the frame's shadow cascades, the extension's own);
     *                  null = no shadows
     */
    public void drawLit(ModelGpuMesh mesh, ModelDrawPlan plan, MaterialTextures textures, JointPalette palette,
                        Matrix4f view, Matrix4f projection, ModelLighting lighting, Consumer<ShaderProgram> stateHook,
                        Extras extras) {
        if (!drawable(mesh, plan) || palette.count() == 0) return;
        ModelAppearance appearance = extras.appearance;
        plan = plan.forAppearance(appearance);
        light.setAtIndex(F32, 0, lighting.skyLight());
        light.setAtIndex(F32, 1, lighting.selfGlow());
        describe(mesh, plan, palette.nativeSkin(), palette.count(), 1, extras.base, appearance);
        mmd_draw.set_light(draw, light);
        if (extras.looks != null) {
            if (extras.looks.length < plan.partCount() * 4) throw new IllegalArgumentException("a look needs 4 numbers a part");
            mmd_draw.set_looks(draw, append(extras.looks, plan.partCount() * 4));
        }
        mmd_draw.set_flags(draw, (extras.translucent ? TRANSLUCENT : 0) | (extras.transition >= 0 ? TRANSITION : 0));
        mmd_draw.set_transition(draw, extras.transition);
        lit(plan, textures, appearance, view, projection, lighting, stateHook);
    }

    /**
     * Lit pass over many instances of one model, in one draw call a material: a model costs its state changes and calls,
     * not its triangles.
     *
     * @param joints each instance's skin matrices, one instance after another, in render space (native memory)
     * @param count  instances
     * @param light  each instance's sky light and own glow ({@link ModelLighting}'s are not read)
     */
    public void drawInstances(ModelGpuMesh mesh, ModelDrawPlan plan, MaterialTextures textures, MemorySegment joints,
                              int jointsEach, int count, float[] light, Matrix4f view, Matrix4f projection,
                              ModelLighting lighting, Consumer<ShaderProgram> stateHook) {
        if (count == 0 || !drawable(mesh, plan)) return;
        if (light.length < count * 2 || joints.byteSize() < 64L * jointsEach * count) {
            throw new IllegalArgumentException(count + " instances need as many poses and lights");
        }
        describe(mesh, plan, joints, jointsEach, count, null, null);
        mmd_draw.set_light(draw, append(light, count * 2));
        mmd_draw.set_flags(draw, 0);
        lit(plan, textures, null, view, projection, lighting, stateHook);
    }

    private void lit(ModelDrawPlan plan, MaterialTextures textures, ModelAppearance appearance, Matrix4f view,
                     Matrix4f projection, ModelLighting lighting, Consumer<ShaderProgram> stateHook) {
        materials(plan, textures, appearance, lighting.baseColor());
        camera(view, projection);
        put(this.view, 128, lighting.cameraPos());
        mmd_view.set_ambient(this.view, lighting.ambient());
        put(this.view, 144, lighting.keyDirection());
        mmd_view.set_fog(this.view, lighting.fog() ? 1 : 0);
        if (stateHook != null || !shadowsOff) {
            int before = GL11.glGetInteger(GL20.GL_CURRENT_PROGRAM);
            litShader.bind();
            if (stateHook != null) {
                stateHook.accept(litShader);
            } else {
                ShadowUniforms.applyDisabled(litShader, extension.shadowTextureUnit());
            }
            shadowsOff = stateHook == null;
            GL20.glUseProgram(before);
        }
        check(ModelDrawAbi.mmd_draw_lit(pass, this.view, draw));
    }

    /** The table of what the plan's materials look like ({@code mmd_material}). */
    private void materials(ModelDrawPlan plan, MaterialTextures textures, ModelAppearance appearance, Vector3fc baseColor) {
        int[] ids = plan.materials();
        MemorySegment table = append((long) MATERIAL_BYTES * ids.length);
        int count = 0;
        for (int id : ids) {
            int texture = textures.textureFor(id);
            if (texture < 0) continue;
            long at = (long) MATERIAL_BYTES * count++;
            mmd_material.set_id(table, at, id);
            mmd_material.set_texture(table, at, texture);
            if (texture > 0) {
                float[] rgba = textures.baseColorFor(id);
                for (int c = 0; c < 4; c++) table.set(F32, at + 8 + c * 4L, rgba == null || rgba.length < 4 ? 1f : rgba[c]);
            } else {
                put(table, at + 8, baseColor);
                mmd_material.set_color(table, at, 3, 1f);
            }
            ModelAppearance.Dye dye = appearance == null ? null : appearance.dye(id);
            mmd_material.set_dye(table, at, dye == null ? 0 : dye.maskTexture() > 0 ? 2 : 1);
            if (dye == null) continue;
            mmd_material.set_dye_mask(table, at, dye.maskTexture());
            MemorySegment.copy(dye.tints(), 0, table, F32, at + 32, 12);
        }
        mmd_draw.set_material_count(draw, count);
        mmd_draw.set_materials(draw, table);
    }

    // ---- flat ----

    /** Every face in {@code color}, no texture, depth-tested. */
    public void drawFlat(ModelGpuMesh mesh, ModelDrawPlan plan, JointPalette palette, Matrix4f view, Matrix4f projection,
                         Vector4fc color) {
        drawFlat(mesh, plan, palette, view, projection, color, null);
    }

    /** .. with an appearance (null = the plain model). */
    public void drawFlat(ModelGpuMesh mesh, ModelDrawPlan plan, JointPalette palette, Matrix4f view, Matrix4f projection,
                         Vector4fc color, ModelAppearance appearance) {
        flat(mesh, plan, palette, null, view, projection, color, appearance);
    }

    /** .. with {@code base} after the joints. */
    public void drawFlat(ModelGpuMesh mesh, ModelDrawPlan plan, JointPalette palette, Matrix4fc base, Matrix4f view,
                         Matrix4f projection, Vector4fc color, ModelAppearance appearance) {
        flat(mesh, plan, palette, base, view, projection, color, appearance);
    }

    /**
     * Queues the model's own edges in {@code into}, which draws them with the frame's other debug shapes; the mesh must
     * live until then.
     *
     * @param base       after the joints, or null
     * @param origin     what the pose is relative to (a game's render origin)
     * @param appearance null = the plain model
     */
    public void wireframe(DebugDraw into, ModelGpuMesh mesh, ModelDrawPlan plan, JointPalette palette, Matrix4fc base,
                          Vector3dc origin, ModelAppearance appearance, DebugStyle style) {
        if (!drawable(mesh, plan) || palette.count() == 0) return;
        describe(mesh, plan.forAppearance(appearance), palette.nativeSkin(), palette.count(), 1, base, appearance);
        into.model(draw, origin, style);
    }

    private void flat(ModelGpuMesh mesh, ModelDrawPlan plan, JointPalette palette, Matrix4fc base, Matrix4f view,
                      Matrix4f projection, Vector4fc rgba, ModelAppearance appearance) {
        if (!drawable(mesh, plan) || palette.count() == 0) return;
        plan = plan.forAppearance(appearance);
        describe(mesh, plan, palette.nativeSkin(), palette.count(), 1, base, appearance);
        camera(view, projection);
        for (int c = 0; c < 4; c++) color.setAtIndex(F32, c, rgba.get(c));
        check(ModelDrawAbi.mmd_draw_flat(pass, this.view, draw, color, 0));
    }

    // ---- the native draw ----

    private long listed;

    /** The {@code mmd_draw} of a pose, as yet without materials, light and looks. */
    private void describe(ModelGpuMesh mesh, ModelDrawPlan plan, MemorySegment joints, int jointsEach, int instances,
                          Matrix4fc base, ModelAppearance appearance) {
        long[] visible = appearance == null ? null : appearance.visibleParts();
        float[] weights = appearance == null || !mesh.hasMorphs() ? null : appearance.morphWeights();
        listed = 0;
        reserve(8L * (visible == null ? 0 : visible.length) + 4L * (weights == null ? 0 : weights.length)
            + 8L * instances + 16L * plan.partCount() + (long) MATERIAL_BYTES * plan.materials().length + 64);
        draw.fill((byte) 0);
        mmd_draw.set_mesh(draw, mesh.pointer());
        mmd_draw.set_plan(draw, plan.pointer());
        mmd_draw.set_mask(draw, plan.mask());
        mmd_draw.set_instances(draw, instances);
        mmd_draw.set_joints(draw, joints);
        mmd_draw.set_joint_count(draw, jointsEach);
        if (base != null) {
            put(this.base, 0, base);
            mmd_draw.set_model(draw, this.base);
        }
        if (visible != null) {
            MemorySegment bits = append(8L * visible.length);
            MemorySegment.copy(visible, 0, bits, I64, 0, visible.length);
            mmd_draw.set_parts(draw, bits);
            mmd_draw.set_part_words(draw, visible.length);
        }
        if (weights != null) {
            mmd_draw.set_weight_count(draw, weights.length);
            mmd_draw.set_weights(draw, append(weights, weights.length));
        }
    }

    private void camera(Matrix4f view, Matrix4f projection) {
        put(this.view, 0, view);
        put(this.view, 64, projection);
    }

    /** The first {@code count} of {@code values}: callers keep larger arrays than a draw needs. */
    private MemorySegment append(float[] values, int count) {
        MemorySegment at = append(4L * count);
        MemorySegment.copy(values, 0, at, F32, 0, count);
        return at;
    }

    /** The next {@code bytes} of the room {@link #describe} reserved for the draw. */
    private MemorySegment append(long bytes) {
        MemorySegment at = lists.asSlice(listed, bytes);
        listed += (bytes + 7) & ~7L;
        return at;
    }

    private void reserve(long bytes) {
        if (bytes <= lists.byteSize()) return;
        listsArena.close();
        listsArena = Arena.ofShared();
        lists = listsArena.allocate(Math.max(bytes, lists.byteSize() * 2), 8);
    }

    private boolean drawable(ModelGpuMesh mesh, ModelDrawPlan plan) {
        return pass != null && mesh != null && plan != null && mesh.isCreated() && mesh.indexCount() > 0;
    }

    /** Release the shaders (meshes are owned by their callers); {@link #initialize} makes them again. */
    public void cleanup() {
        if (!initialized) return;
        initialized = false;
        litShader = null;
        if (pass == null) return;
        try {
            ModelDrawAbi.mmd_pass_destroy(pass);
        } finally {
            pass = null;
        }
    }
}
