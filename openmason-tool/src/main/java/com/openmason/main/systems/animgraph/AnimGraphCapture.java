package com.openmason.main.systems.animgraph;

import com.openmason.api.viewport.HeldItemProvider;
import com.openmason.engine.character.CharacterDefinition;
import com.openmason.main.systems.animation.HeldItemPreview;
import com.openmason.main.systems.character.CharacterDocument;
import com.openmason.main.systems.mcp.PreviewViewport;

import java.util.List;
import java.util.Map;
import java.util.function.Supplier;

/**
 * Pictures of the open graph's preview for the {@code viewport_*} MCP tools ({@code view: animgraph}): the character as the
 * graph poses it, also from its own eyes. No tab shows it; graphs are edited in the C++ editor (OpenMason #203). Goes with
 * those tools (#9). GL thread only.
 */
public final class AnimGraphCapture implements PreviewViewport, AutoCloseable {

    private static final int DEFAULT_WIDTH = 1024;
    private static final int DEFAULT_HEIGHT = 576;

    private final AnimGraphSessions sessions;
    private final HeldItemPreview held;
    private AnimGraphPreview preview;
    private CharacterDocument framedFor;

    public AnimGraphCapture(AnimGraphSessions sessions, Supplier<List<HeldItemProvider>> heldItems) {
        this.sessions = sessions;
        this.held = new HeldItemPreview(heldItems);
    }

    @Override
    public String viewName() {
        return "animgraph";
    }

    @Override
    public int[] renderFrame(int width, int height) {
        AnimGraphSession s = sessions.current().orElse(null);
        if (s == null) return null;
        AnimGraphPreview p = preview();
        CharacterDocument character = s.character();
        frame(p, character, false);
        s.setEyes(p.eyes);  // a newly opened graph follows the preview's Eyes switch
        s.step(0f);  // builds the instance and poses the current frame; no time passes
        AnimGraphPreview.EyesInput eyes = null;
        if (character != null) {
            CharacterDefinition definition = character.definition();
            eyes = new AnimGraphPreview.EyesInput(character.rig(), definition, s::composeFirstPerson);
        }
        int tex = p.render(character == null ? null : character.geometry(), s.previewProblem() == null ? s.palette() : null,
                size(width, p.width(), DEFAULT_WIDTH), size(height, p.height(), DEFAULT_HEIGHT), eyes);
        return new int[] {tex, p.width(), p.height()};
    }

    private static int size(int asked, int last, int standard) {
        return asked > 0 ? asked : last > 0 ? last : standard;
    }

    @Override
    public Map<String, Object> eyes(Boolean enabled, Float yaw, Float pitch, Float fov, Boolean armsFollowLook, boolean reset) {
        AnimGraphPreview p = preview();
        if (enabled != null) {
            p.eyes = enabled;
            sessions.current().ifPresent(s -> s.setEyes(enabled));
        }
        PreviewViewport.applyEyes(p.eyesView, yaw, pitch, fov, armsFollowLook, reset);
        if (p.eyes) renderFrame(0, 0);
        return PreviewViewport.eyesState(p.eyes, p.eyesView, p.eyes ? p.eyesProblem() : null);
    }

    @Override
    public Map<String, Object> view(ViewRequest r) {
        if (r.hideParts() != null || r.hideGroups() != null || r.mesh() != null || r.skeleton() != null) {
            throw new IllegalArgumentException("the animgraph preview takes camera fields only");
        }
        AnimGraphPreview p = preview();
        frame(p, sessions.current().map(AnimGraphSession::character).orElse(null), r.frame());
        p.setOrbit(r.target(), r.distance(), r.yaw(), r.pitch());
        return PreviewViewport.orbitState(p.orbitState());
    }

    @Override
    public Map<String, Object> held(boolean set, String item, boolean list) {
        if (set) held.select(item);
        if (set && held.active()) renderFrame(0, 0);
        return PreviewViewport.heldState(held, list);
    }

    /** Looks at the whole character when it is another one, or when asked to. */
    private void frame(AnimGraphPreview p, CharacterDocument character, boolean again) {
        if (character == null || (framedFor == character && !again)) return;
        p.frame(character.boundsMin(), character.boundsMax());
        framedFor = character;
    }

    private AnimGraphPreview preview() {
        if (preview == null) {
            preview = new AnimGraphPreview();
            preview.held = held;
        }
        return preview;
    }

    @Override
    public void close() {
        if (preview != null) preview.close();
        preview = null;
        framedFor = null;
    }
}
