package com.openmason.main.systems.mcp;

import java.util.Map;

/**
 * A preview viewport of its own (the open clip's, the open animation graph's) as MCP sees it: renders its current
 * frame on demand (so a capture never reads a stale frame) and switches its Eyes preview (the character in first
 * person, {@code animation.EyesView}). No tab shows the clip; it is edited in the C++ editor (save with
 * {@code anim_save}), and {@code viewport_capture} pictures it. GL thread only.
 */
public interface PreviewViewport {

    /** The preview's capture name ({@code viewport_capture view}). */
    String viewName();

    /**
     * Renders the current frame now; {@code width}/{@code height} 0 = the size it was last shown at (a default when
     * never shown). Returns {texture, width, height}, or null when there is nothing to show (no clip / graph open).
     */
    int[] renderFrame(int width, int height);

    /**
     * Applies an Eyes request (null fields keep their value; {@code reset} first restores look 0/0, FOV 70 and arms
     * following the look) and returns the state: enabled, yaw, pitch, fov, arms_follow_look, problem.
     */
    Map<String, Object> eyes(Boolean enabled, Float yaw, Float pitch, Float fov, Boolean armsFollowLook, boolean reset);

    /**
     * Holds {@code item} ("providerId:itemId" or a bare id; blank = empty hands) when {@code set}, else only reads;
     * returns {item, label, socket, problem} plus {@code items} (every holdable "providerId:itemId") when
     * {@code list}.
     */
    Map<String, Object> held(boolean set, String item, boolean list);

    /**
     * A change to the preview's own orbit camera and display ({@code viewport_preview}); null fields keep their value.
     * Angles in degrees on the Scene camera's convention (models face -Z: front = yaw 180, pitch + = from above).
     * {@code frame} re-centres on the model first; {@code hideParts} (part names or ids) and {@code hideGroups}
     * (vertex groups, hidden like the game's covered skin) REPLACE the current sets ([] shows everything).
     */
    record ViewRequest(float[] target, Float distance, Float yaw, Float pitch, boolean frame,
                       java.util.List<String> hideParts, java.util.List<String> hideGroups,
                       Boolean mesh, Boolean skeleton) {}

    /** Applies {@code request} and returns the view state; unsupported previews throw. */
    default Map<String, Object> view(ViewRequest request) {
        throw new UnsupportedOperationException(viewName() + " has no view controls");
    }

    /** {time, duration, fps} of what the preview shows, or null when it has no timeline (nothing open / a graph). */
    default float[] timeline() {
        return null;
    }

    /** Moves the preview's timeline to {@code time} seconds (clamped); false when it has none. */
    default boolean seek(float time) {
        return false;
    }

    /** The visible-part bitset for {@link com.openmason.engine.rendering.model.draw.ModelAppearance#setVisible}. */
    static long[] visibleParts(java.util.List<com.openmason.engine.entity.model.EntityPart> parts,
                               java.util.Set<String> hidden) {
        if (hidden.isEmpty() || parts == null) return null;
        long[] bits = new long[Math.max(1, (parts.size() + 63) / 64)];
        for (int i = 0; i < parts.size(); i++) {
            var p = parts.get(i);
            if (!hidden.contains(p.name()) && !hidden.contains(p.id())) bits[i >>> 6] |= 1L << (i & 63);
        }
        return bits;
    }

    /** The orbit part of a view state: {target, distance, yaw, pitch} (degrees). */
    static Map<String, Object> orbitState(float[] orbit) {
        Map<String, Object> m = new java.util.LinkedHashMap<>();
        m.put("target", java.util.List.of(McpNumbers.round4(orbit[0]), McpNumbers.round4(orbit[1]),
                McpNumbers.round4(orbit[2])));
        m.put("distance", McpNumbers.round4(orbit[3]));
        float yaw = orbit[4] % 360f;
        m.put("yaw", McpNumbers.round4(yaw < 0 ? yaw + 360f : yaw));
        m.put("pitch", McpNumbers.round4(orbit[5]));
        return m;
    }

    /** The held-item map shared by the implementations. */
    static Map<String, Object> heldState(com.openmason.main.systems.animation.HeldItemPreview held, boolean list) {
        Map<String, Object> m = new java.util.LinkedHashMap<>(held.state());
        if (list) {
            java.util.List<String> ids = new java.util.ArrayList<>();
            for (var p : held.providers()) {
                for (var i : p.items()) ids.add(p.id() + ":" + i.id());
            }
            m.put("items", ids);
        }
        return m;
    }

    /** The Eyes state map shared by the implementations. */
    static Map<String, Object> eyesState(boolean enabled, com.openmason.main.systems.animation.EyesView view,
                                         String problem) {
        Map<String, Object> m = new java.util.LinkedHashMap<>();
        m.put("enabled", enabled);
        m.put("yaw", view.yaw());
        m.put("pitch", view.pitch());
        m.put("fov", view.fov());
        m.put("arms_follow_look", view.armsFollowLook());
        m.put("problem", problem);
        return m;
    }

    /** Applies the request fields shared by the implementations to {@code view}. */
    static void applyEyes(com.openmason.main.systems.animation.EyesView view, Float yaw, Float pitch, Float fov,
                          Boolean armsFollowLook, boolean reset) {
        if (reset) view.reset();
        if (yaw != null || pitch != null) {
            view.setLook(yaw != null ? yaw : view.yaw(), pitch != null ? pitch : view.pitch());
        }
        if (fov != null) view.setFov(fov);
        if (armsFollowLook != null) view.setArmsFollowLook(armsFollowLook);
    }
}
