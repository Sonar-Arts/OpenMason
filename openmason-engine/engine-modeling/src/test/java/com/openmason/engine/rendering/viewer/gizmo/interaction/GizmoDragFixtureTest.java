package com.openmason.engine.rendering.viewer.gizmo.interaction;

import com.openmason.engine.rendering.viewer.gizmo.GizmoState;
import com.openmason.engine.rendering.viewer.gizmo.SnapSettings;
import com.openmason.engine.rendering.viewer.gizmo.modes.IGizmoMode;
import com.openmason.engine.rendering.viewer.gizmo.modes.RotateMode;
import com.openmason.engine.rendering.viewer.gizmo.modes.ScaleMode;
import com.openmason.engine.rendering.viewer.gizmo.modes.TranslateMode;
import com.openmason.engine.rendering.viewer.transform.TransformLimits;
import com.openmason.engine.rendering.viewer.transform.TransformState;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.joml.Vector4f;
import org.junit.jupiter.api.Test;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Random;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * The mouse paths the C++ editor's gizmo (cenda/apps/editor, view/gizmo) is held to: ctest {@code editor_core} replays
 * {@code cenda/tests/fixtures/editor/gizmo_drags.txt}, and this test holds the file to the Java gizmo. Recorded with
 * {@code -Dopenmason.gizmo.record=true}, never from the C++ side.
 */
class GizmoDragFixtureTest {

    private static final Path FILE = Path.of("../cenda/tests/fixtures/editor/gizmo_drags.txt");

    private final StringBuilder out = new StringBuilder();

    @Test
    void theFixtureIsWhatThisGizmoDoes() throws Exception {
        record();
        if (Boolean.getBoolean("openmason.gizmo.record")) {
            Files.writeString(FILE, out);
        }
        String[] expected = Files.readString(FILE).trim().split("\\s+");
        String[] actual = out.toString().trim().split("\\s+");
        assertEquals(expected.length, actual.length);
        for (int i = 0; i < expected.length; i++) {
            if (expected[i].equals(actual[i])) continue;
            float e = Float.parseFloat(expected[i]);
            assertEquals(e, Float.parseFloat(actual[i]), 1e-5f * Math.max(1f, Math.abs(e)), "word " + i);
        }
        assertTrue(expected.length > 5000);
    }

    /** Per case: case, eye (view, projection, size), start; then at (hover: the handle) and, for a drag, a to per move. */
    private void record() {
        Random random = new Random(199);
        for (int i = 0; i < 60; i++) {
            GizmoState.Mode mode = GizmoState.Mode.values()[i % 3];
            boolean uniform = i % 2 == 0;
            boolean snap = i % 4 == 1;
            float increment = new float[] {0.5f, 0.25f, 1f}[random.nextInt(3)];
            float size = between(random, 0.5f, 2.5f);
            int width = 600 + random.nextInt(900);
            int height = 400 + random.nextInt(600);

            TransformState object = new TransformState(TransformLimits.UNBOUNDED);
            object.setPosition(between(random, -4, 4), between(random, -2, 4), between(random, -4, 4));
            object.setRotation(between(random, -180, 180), between(random, -180, 180), between(random, -180, 180));
            object.setScale(between(random, 0.2f, 3), between(random, 0.2f, 3), between(random, 0.2f, 3));
            Vector3f center = position(object);
            Vector3f eye = new Vector3f(between(random, -1, 1), between(random, -0.8f, 1), between(random, -1, 1))
                    .normalize().mul(between(random, 4, 14)).add(center);
            Matrix4f view = new Matrix4f().lookAt(eye, new Vector3f(center).add(between(random, -1, 1), 0, 0), new Vector3f(0, 1, 0));
            Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(between(random, 30, 80)),
                    (float) width / height, 0.1f, 1000f);

            GizmoState state = new GizmoState();
            state.setCurrentMode(mode);
            state.setUniformScaling(uniform);
            GizmoInteractionHandler gizmo = new GizmoInteractionHandler(state, object, new SnapSettings() {
                @Override public boolean isSnapEnabled() { return snap; }
                @Override public float getSnapIncrement() { return increment; }
            });
            IGizmoMode handles = switch (mode) {
                case TRANSLATE -> new TranslateMode();
                case ROTATE -> new RotateMode();
                case SCALE -> new ScaleMode();
            };

            words("case", mode.name(), uniform, snap, increment, size, width, height);
            numbers("view", view.get(new float[16]));
            numbers("projection", projection.get(new float[16]));
            numbers("start", values(object));

            List<GizmoPart> parts = handles.getInteractiveParts(center, size);
            GizmoPart aim = parts.get(random.nextInt(parts.size()));
            Vector3f point = aim.getCenter();
            if (aim.getType() == GizmoPart.PartType.CIRCLE) {
                double turn = random.nextDouble() * 2 * Math.PI;
                float a = (float) Math.cos(turn) * size;
                float b = (float) Math.sin(turn) * size;
                point.add(aim.getConstraint() == AxisConstraint.X ? new Vector3f(0, a, b)
                        : aim.getConstraint() == AxisConstraint.Y ? new Vector3f(a, 0, b) : new Vector3f(a, b, 0));
            }
            Vector4f clip = new Matrix4f(projection).mul(view).transform(new Vector4f(point, 1));
            float x = (clip.x / clip.w * 0.5f + 0.5f) * width + between(random, -6, 6);
            float y = (0.5f - clip.y / clip.w * 0.5f) * height + between(random, -6, 6);
            gizmo.updateCamera(view, projection, width, height);
            gizmo.setGizmoWorldCenter(center);
            gizmo.handleMouseMove(x, y, parts);
            GizmoPart hovered = state.getHoveredPart();
            words("at", x, y, hovered == null ? "nothing" : hovered.getConstraint() == AxisConstraint.NONE ? "ALL"
                    : hovered.getConstraint().name());
            // The middle box takes hold here but moves nothing (DragHandler leaves NONE out).
            if (hovered == null || hovered.getConstraint() == AxisConstraint.NONE) continue;
            assertTrue(gizmo.handleMousePress(x, y));
            for (int move = 0; move < 8; move++) {
                x += between(random, -60, 60);
                y += between(random, -60, 60);
                Vector3f now = position(object);
                gizmo.updateCamera(view, projection, width, height);
                gizmo.setGizmoWorldCenter(now);
                gizmo.handleMouseMove(x, y, handles.getInteractiveParts(now, size));
                words("to", x, y);
                numbers("is", values(object));
            }
            gizmo.handleMouseRelease(x, y);
        }
    }

    private static Vector3f position(TransformState t) {
        return new Vector3f(t.getPositionX(), t.getPositionY(), t.getPositionZ());
    }

    private static float[] values(TransformState t) {
        return new float[] {t.getPositionX(), t.getPositionY(), t.getPositionZ(), t.getRotationX(), t.getRotationY(),
                t.getRotationZ(), t.getScaleX(), t.getScaleY(), t.getScaleZ()};
    }

    private static float between(Random random, float low, float high) {
        return low + random.nextFloat() * (high - low);
    }

    private void words(Object... words) {
        for (int i = 0; i < words.length; i++) out.append(i == 0 ? "" : " ").append(words[i]);
        out.append('\n');
    }

    private void numbers(String name, float[] values) {
        out.append(name);
        for (float v : values) out.append(' ').append(v);
        out.append('\n');
    }
}
