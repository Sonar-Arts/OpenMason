package com.openmason.main.systems.animation;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.api.viewport.HeldItemProvider;
import com.openmason.engine.character.CharacterDefinition;
import com.openmason.engine.character.CharacterOverlay;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.RigJoint;
import com.openmason.main.systems.character.CharacterDocument;
import com.openmason.main.systems.mcp.PreviewViewport;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.Supplier;

/**
 * Pictures of the open clip's preview for the {@code viewport_*} MCP tools ({@code view: animation}): the model as the
 * clip poses it, also from its own eyes. No tab shows it; clips are edited in the C++ editor (OpenMason #204). Goes with
 * those tools (#9). GL thread only.
 */
public final class AnimationCapture implements PreviewViewport, AutoCloseable {

    private static final Logger logger = LoggerFactory.getLogger(AnimationCapture.class);

    private static final int DEFAULT_WIDTH = 1024;
    private static final int DEFAULT_HEIGHT = 576;
    private static final float[] SKELETON = {0.55f, 0.85f, 1f, 0.9f};
    private static final float[] TARGET = {1f, 0.9f, 0.2f, 1f};
    private static final float[] POLE = {0.3f, 0.9f, 0.9f, 1f};

    private final AnimationSessions sessions;
    private final HeldItemPreview held;
    private AnimationViewport viewport;
    private AnimationSession framedFor;

    public AnimationCapture(AnimationSessions sessions, Supplier<List<HeldItemProvider>> heldItems) {
        this.sessions = sessions;
        this.held = new HeldItemPreview(heldItems);
    }

    @Override
    public String viewName() {
        return "animation";
    }

    @Override
    public int[] renderFrame(int width, int height) {
        AnimationSession doc = sessions.current().orElse(null);
        if (doc == null) return null;
        AnimationViewport p = viewport();
        frame(doc, false);
        int w = size(width, p.width(), DEFAULT_WIDTH);
        int h = size(height, p.height(), DEFAULT_HEIGHT);
        JointPalette palette = doc.poseAt(doc.time());
        Matrix4f base = doc.baseMatrix(doc.time());
        CharacterOverlay overlay;
        try {
            overlay = doc.overlay();
        } catch (RuntimeException e) {
            overlay = null;
        }
        fillOverlay(doc, overlay, base);
        int tex = p.render(doc.model().geometry(), palette, w, h, doc.morphWeights(doc.time()),
                eyesInput(doc, base));
        return new int[] {tex, p.width(), p.height()};
    }

    private static int size(int asked, int last, int standard) {
        return asked > 0 ? asked : last > 0 ? last : standard;
    }

    @Override
    public Map<String, Object> eyes(Boolean enabled, Float yaw, Float pitch, Float fov, Boolean armsFollowLook,
                                    boolean reset) {
        AnimationViewport p = viewport();
        if (enabled != null) p.eyes = enabled;
        PreviewViewport.applyEyes(p.eyesView, yaw, pitch, fov, armsFollowLook, reset);
        if (p.eyes && sessions.current().isPresent()) renderFrame(0, 0);
        return PreviewViewport.eyesState(p.eyes, p.eyesView, p.eyes ? p.eyesProblem() : null);
    }

    @Override
    public Map<String, Object> view(ViewRequest r) {
        AnimationSession doc = sessions.current().orElse(null);
        AnimationViewport p = viewport();
        frame(doc, r.frame());
        p.setOrbit(r.target(), r.distance(), r.yaw(), r.pitch());
        if (r.mesh() != null) p.showMesh = r.mesh();
        if (r.skeleton() != null) p.showSkeleton = r.skeleton();
        if (r.hideParts() != null) {
            p.hiddenParts.clear();
            p.hiddenParts.addAll(r.hideParts());
        }
        if (r.hideGroups() != null) p.hiddenGroups = Set.copyOf(r.hideGroups());
        Map<String, Object> m = PreviewViewport.orbitState(p.orbitState());
        m.put("mesh", p.showMesh);
        m.put("skeleton", p.showSkeleton);
        m.put("hidden_parts", List.copyOf(p.hiddenParts));
        m.put("hidden_groups", List.copyOf(p.hiddenGroups));
        if (doc != null) {
            var geometry = doc.model().geometry();
            List<String> parts = new ArrayList<>();
            Set<String> known = new HashSet<>();
            for (var part : geometry.parts()) {
                parts.add(part.name());
                known.add(part.name());
                known.add(part.id());
            }
            m.put("parts", parts);
            List<String> groups = geometry.maskPlan() != null ? geometry.maskPlan().groupNames() : List.of();
            m.put("groups", groups);
            List<String> unknown = new ArrayList<>();
            for (String h : p.hiddenParts) if (!known.contains(h)) unknown.add("part " + h);
            for (String g : p.hiddenGroups) if (!groups.contains(g)) unknown.add("group " + g);
            if (!unknown.isEmpty()) m.put("unknown", unknown);
            m.put("time", doc.time());
            m.put("duration", doc.duration());
            m.put("fps", doc.fps());
        }
        return m;
    }

    @Override
    public Map<String, Object> held(boolean set, String item, boolean list) {
        if (set) held.select(item);
        if (set && held.active() && sessions.current().isPresent()) renderFrame(0, 0);
        return PreviewViewport.heldState(held, list);
    }

    @Override
    public float[] timeline() {
        AnimationSession doc = sessions.current().orElse(null);
        return doc == null ? null : new float[] {doc.time(), doc.duration(), doc.fps()};
    }

    @Override
    public boolean seek(float time) {
        AnimationSession doc = sessions.current().orElse(null);
        if (doc == null) return false;
        doc.setTime(time);
        return true;
    }

    /** What the Eyes preview re-poses with: the session's last locals under the eye-anchored base. */
    private static AnimationViewport.EyesInput eyesInput(AnimationSession doc, Matrix4f base) {
        CharacterDocument model = doc.model();
        CharacterDefinition character;
        try {
            character = model.definition();
        } catch (RuntimeException e) {
            return null;
        }
        return new AnimationViewport.EyesInput(model.rig(), character, base, doc::poseWith);
    }

    private void fillOverlay(AnimationSession doc, CharacterOverlay overlay, Matrix4f base) {
        var lines = viewport.lines();
        lines.clear();
        Vector3f a = new Vector3f(), b = new Vector3f();
        if (overlay != null && viewport.showSkeleton) {
            float[] p = overlay.points(), t = overlay.tails();
            var joints = doc.model().rig().joints();
            for (int i = 0; i < overlay.jointCount(); i++) {
                float[] col = SKELETON;
                base.transformPosition(p[i * 3], p[i * 3 + 1], p[i * 3 + 2], a);
                base.transformPosition(t[i * 3], t[i * 3 + 1], t[i * 3 + 2], b);
                if (a.distanceSquared(b) > 1e-10f) lines.line(a.x, a.y, a.z, b.x, b.y, b.z, col);
                int parent = joints.get(i).parent();
                if (parent >= 0 && joints.get(i).kind() != RigJoint.Kind.BONE
                        || parent >= 0 && joints.get(parent).kind() != RigJoint.Kind.BONE) {
                    base.transformPosition(p[parent * 3], p[parent * 3 + 1], p[parent * 3 + 2], b);
                    lines.line(b.x, b.y, b.z, a.x, a.y, a.z, new float[] {col[0], col[1], col[2], 0.45f});
                }
                lines.point(a.x, a.y, a.z, col, 5f);
            }
        }
        // Control-rig handles.
        try {
            JsonNode handles = new ObjectMapper().readTree(doc.authoring().handles(doc.time()));
            for (JsonNode h : handles) {
                float[] tg = floats(h.path("target")), end = floats(h.path("end"));
                float w = (float) h.path("weight").asDouble();
                base.transformPosition(tg[0], tg[1], tg[2], a);
                base.transformPosition(end[0], end[1], end[2], b);
                float[] col = {TARGET[0], TARGET[1], TARGET[2], 0.35f + 0.65f * w};
                lines.point(a.x, a.y, a.z, col, 10f);
                lines.line(b.x, b.y, b.z, a.x, a.y, a.z, col);
                if (h.has("pole")) {
                    float[] pl = floats(h.path("pole"));
                    base.transformPosition(pl[0], pl[1], pl[2], b);
                    lines.point(b.x, b.y, b.z, POLE, 7f);
                }
            }
        } catch (Exception e) {
            logger.debug("Could not read control-rig handles", e);
        }
    }

    private static float[] floats(JsonNode a) {
        return new float[] {(float) a.path(0).asDouble(), (float) a.path(1).asDouble(), (float) a.path(2).asDouble()};
    }

    /** Looks at the whole model when it is another clip, or when asked to. */
    private void frame(AnimationSession doc, boolean again) {
        if (doc == null || (framedFor == doc && !again)) return;
        viewport().frame(doc.model().boundsMin(), doc.model().boundsMax());
        framedFor = doc;
    }

    private AnimationViewport viewport() {
        if (viewport == null) {
            viewport = new AnimationViewport();
            viewport.held = held;
        }
        return viewport;
    }

    @Override
    public void close() {
        if (viewport != null) viewport.close();
        viewport = null;
        framedFor = null;
    }
}
