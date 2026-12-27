package com.openmason.main.systems.animation;

import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.rendering.model.draw.ModelLighting;
import com.openmason.engine.rendering.model.draw.ModelRenderer;
import com.openmason.engine.rendering.model.draw.UploadedModel;
import com.openmason.engine.rig.JointPalette;
import com.openmason.main.systems.particles.PreviewGround;
import com.openmason.main.systems.viewport.viewportRendering.common.OverlayLines;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.joml.Vector4f;

import java.nio.ByteBuffer;

import static org.lwjgl.opengl.GL33C.*;

/**
 * The Animation tab's viewport (OpenMason #165; USER DECISION 2026-11-25: its own viewport, not the Scene's): the
 * animated model drawn by the engine {@link ModelRenderer} with the session's palette, plus an overlay of lines and
 * points (skeleton, the selected joint, control-rig targets, poles) into its own frame buffer. Presentation only:
 * poses come from the native authoring session, picking from the native character overlay. GL thread only.
 */
final class AnimationViewport implements AutoCloseable {

    static final float FOV = (float) Math.toRadians(45);

    boolean showMesh = true;
    boolean showSkeleton = true;
    boolean xray = true;
    /** The Eyes preview: the character seen by itself in first person (see {@link EyesView}). */
    boolean eyes;
    final EyesView eyesView = new EyesView();
    private String eyesProblem;
    /** The held item (a game's {@code HeldItemProvider}); set by the workspace, null = none. */
    HeldItemPreview held;

    /** What the Eyes preview needs beside the shown pose. */
    record EyesInput(com.openmason.engine.rig.Rig rig, com.openmason.engine.character.CharacterDefinition character,
                     org.joml.Matrix4fc modelBase, EyesView.Poser poser) {}

    private final ModelRenderer renderer = new ModelRenderer();
    private final PreviewGround ground = new PreviewGround();
    final Matrix4f view = new Matrix4f();
    final Matrix4f projection = new Matrix4f();
    final Matrix4f viewProjection = new Matrix4f();
    private final Matrix4f inverse = new Matrix4f();
    private final Vector3f eye = new Vector3f();
    private final Vector3f target = new Vector3f(0, 0.9f, 0);
    private final Vector4f flat = new Vector4f(0.72f, 0.74f, 0.78f, 1f);
    private float yaw = (float) Math.toRadians(210);
    private float pitch = 0.15f;
    private float distance = 3.5f;
    private EntityGeometry uploadedFor;
    private UploadedModel gpu;
    private int fbo, colorTex, depthRb, width, height;
    private final OverlayLines lines = new OverlayLines();

    AnimationViewport() {
        renderer.initialize();
    }

    void frame(float[] min, float[] max) {
        target.set((min[0] + max[0]) / 2, (min[1] + max[1]) / 2, (min[2] + max[2]) / 2);
        float dx = max[0] - min[0], dy = max[1] - min[1], dz = max[2] - min[2];
        float radius = (float) Math.max(0.2, Math.sqrt(dx * dx + dy * dy + dz * dz) / 2);
        distance = Math.max(0.5f, radius / (float) Math.tan(FOV / 2) * 1.2f);
    }

    /** Part names / ids and vertex groups the preview leaves out (MCP {@code viewport_preview}). */
    final java.util.Set<String> hiddenParts = new java.util.LinkedHashSet<>();
    java.util.Set<String> hiddenGroups = java.util.Set.of();

    /** {target x, y, z, distance, yaw deg, pitch deg}. */
    float[] orbitState() {
        return new float[] {target.x, target.y, target.z, distance, (float) Math.toDegrees(yaw),
                (float) Math.toDegrees(pitch)};
    }

    /** Sets the orbit (null = keep); angles in degrees, clamped like the mouse controls (distance from 0.05). */
    void setOrbit(float[] t, Float dist, Float yawDeg, Float pitchDeg) {
        if (t != null) target.set(t[0], t[1], t[2]);
        if (dist != null) distance = Math.max(0.05f, Math.min(80f, dist));
        if (yawDeg != null) yaw = (float) Math.toRadians(yawDeg);
        if (pitchDeg != null) pitch = (float) Math.max(-1.45, Math.min(1.45, Math.toRadians(pitchDeg)));
    }

    void orbit(float dx, float dy) {
        yaw -= dx * 0.01f;
        pitch = Math.max(-1.45f, Math.min(1.45f, pitch + dy * 0.01f));
    }

    void zoom(float wheel) {
        distance = Math.max(0.2f, Math.min(80f, distance * (float) Math.pow(0.88, wheel)));
    }

    void pan(float dx, float dy) {
        Vector3f right = new Vector3f((float) Math.cos(yaw), 0, (float) -Math.sin(yaw));
        float s = distance * 0.0016f;
        target.add(right.mul(-dx * s)).add(0, dy * s, 0);
    }

    OverlayLines lines() {
        return lines;
    }

    Vector3f eye() {
        return new Vector3f(eye);
    }

    int render(EntityGeometry geometry, JointPalette palette, int w, int h) {
        return render(geometry, palette, w, h, null);
    }

    /** Shape keys (#171): appearance carrying the clip's morph weights (one per target; null = defaults). */
    final com.openmason.engine.rendering.model.draw.ModelAppearance appearance =
            new com.openmason.engine.rendering.model.draw.ModelAppearance();

    int render(EntityGeometry geometry, JointPalette palette, int w, int h, float[] morphWeights) {
        return render(geometry, palette, w, h, morphWeights, null);
    }

    /** Why the Eyes preview could not draw the last frame (null when it drew, or is off). */
    String eyesProblem() {
        return eyesProblem;
    }

    /** Whether the last frame was drawn from the character's eyes. */
    boolean drewEyes() {
        return eyes && eyesProblem == null;
    }

    int width() {
        return width;
    }

    int height() {
        return height;
    }

    int render(EntityGeometry geometry, JointPalette palette, int w, int h, float[] morphWeights, EyesInput eyesInput) {
        if (w < 8 || h < 8) return colorTex;
        appearance.setMorphWeights(morphWeights);
        appearance.setVisible(com.openmason.main.systems.mcp.PreviewViewport.visibleParts(
                geometry != null ? geometry.parts() : null, hiddenParts));
        appearance.setHiddenGroups(hiddenGroups);
        ensureTarget(w, h);
        boolean firstPerson = false;
        eyesProblem = null;
        if (eyes) {
            firstPerson = eyesInput != null && eyesView.update(eyesInput.rig(), eyesInput.character(), palette,
                    eyesInput.modelBase(), eyesInput.poser(), w, h);
            if (!firstPerson) eyesProblem = eyesInput == null ? "no character" : eyesView.problem();
        }
        if (firstPerson) {
            view.set(eyesView.view());
            projection.set(eyesView.worldProjection());
            eye.set(eyesView.eyes());
        } else {
            eye.set((float) (Math.sin(yaw) * Math.cos(pitch)), (float) Math.sin(pitch), (float) (Math.cos(yaw) * Math.cos(pitch)))
                    .mul(distance).add(target);
            view.setLookAt(eye.x, eye.y, eye.z, target.x, target.y, target.z, 0f, 1f, 0f);
            projection.setPerspective(FOV, w / (float) h, 0.02f, 400f);
        }
        projection.mul(view, viewProjection);
        JointPalette drawPalette = firstPerson ? eyesView.palette() : palette;
        Matrix4f drawProjection = firstPerson ? eyesView.projection() : projection;
        int prevFbo = glGetInteger(GL_FRAMEBUFFER_BINDING);
        int[] vp = new int[4];
        float[] clear = new float[4];
        glGetIntegerv(GL_VIEWPORT, vp);
        glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
        boolean scissor = glIsEnabled(GL_SCISSOR_TEST), depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND);
        try {
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glViewport(0, 0, width, height);
            glDisable(GL_SCISSOR_TEST);
            glClearColor(PreviewGround.CLEAR[0], PreviewGround.CLEAR[1], PreviewGround.CLEAR[2], 1f);
            glClearDepth(1.0);
            glDepthMask(true);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LESS);
            ground.draw(viewProjection, PreviewGround.seatHeight(geometry));
            if (showMesh && geometry != null && palette != null && geometry.indices().length > 0) {
                if (uploadedFor != geometry) {
                    if (gpu != null) gpu.close();
                    gpu = UploadedModel.upload(geometry);
                    uploadedFor = geometry;
                }
                if (geometry.materials().isEmpty()) {
                    renderer.drawFlat(gpu.mesh(), gpu.plan(), drawPalette, view, drawProjection, flat, appearance);
                } else {
                    renderer.drawLit(gpu.mesh(), gpu.plan(), gpu, drawPalette, view, drawProjection,
                            ModelLighting.preview(view), null, appearance);
                }
                if (held != null && held.active()) {
                    held.draw(geometry, eyesInput != null ? eyesInput.character() : null, drawPalette, view,
                            drawProjection);
                }
            }
            if (!firstPerson) {
                lines.draw(view, projection, xray);
            }
        } finally {
            glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
            glViewport(vp[0], vp[1], vp[2], vp[3]);
            glClearColor(clear[0], clear[1], clear[2], clear[3]);
            if (scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
            if (depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
            if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        }
        return colorTex;
    }

    /** The model-space ray through a pixel of the last frame: origin then direction. */
    float[] ray(float px, float py) {
        if (width == 0 || height == 0) return null;
        float nx = px / width * 2f - 1f, ny = 1f - py / height * 2f;
        viewProjection.invert(inverse);
        Vector4f near = new Vector4f(nx, ny, -1f, 1f).mul(inverse);
        Vector4f far = new Vector4f(nx, ny, 1f, 1f).mul(inverse);
        near.div(near.w);
        far.div(far.w);
        return new float[] {near.x, near.y, near.z, far.x - near.x, far.y - near.y, far.z - near.z};
    }

    /** Screen position (pixels in the last frame) of a model-space point, or null behind the camera. */
    float[] project(float x, float y, float z) {
        Vector4f p = new Vector4f(x, y, z, 1f).mul(viewProjection);
        if (p.w <= 1e-6f) return null;
        return new float[] {(p.x / p.w * 0.5f + 0.5f) * width, (1f - (p.y / p.w * 0.5f + 0.5f)) * height};
    }

    float tolerancePerDistance() {
        return (float) (Math.tan(FOV / 2) * 2 / Math.max(1, height) * 8);
    }

    private void ensureTarget(int w, int h) {
        if (w == width && h == height && fbo != 0) return;
        releaseTarget();
        width = w;
        height = h;
        int prevFbo = glGetInteger(GL_FRAMEBUFFER_BINDING), prevTex = glGetInteger(GL_TEXTURE_BINDING_2D);
        colorTex = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, colorTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, (ByteBuffer) null);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, prevTex);
        depthRb = glGenRenderbuffers();
        glBindRenderbuffer(GL_RENDERBUFFER, depthRb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRb);
        glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
    }

    private void releaseTarget() {
        if (fbo != 0) glDeleteFramebuffers(fbo);
        if (colorTex != 0) glDeleteTextures(colorTex);
        if (depthRb != 0) glDeleteRenderbuffers(depthRb);
        fbo = colorTex = depthRb = 0;
    }

    @Override
    public void close() {
        eyesView.close();
        if (held != null) held.close();
        releaseTarget();
        if (gpu != null) gpu.close();
        gpu = null;
        uploadedFor = null;
        lines.close();
        ground.close();
        renderer.cleanup();
    }
}
