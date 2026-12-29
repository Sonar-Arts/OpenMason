package com.openmason.main.systems.uiEditor;

import com.fasterxml.jackson.databind.JsonNode;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.main.systems.uiEditor.canvas.AlignDistribute;
import com.openmason.main.systems.uiEditor.canvas.Box;
import com.openmason.main.systems.uiEditor.canvas.CanvasTransform;
import com.openmason.main.systems.uiEditor.canvas.ResizeHandle;
import com.openmason.main.systems.uiEditor.canvas.ResizeMath;
import com.openmason.main.systems.uiEditor.canvas.SnapEngine;
import com.openmason.main.systems.uiEditor.timeline.ClipEdits;
import com.openmason.main.systems.uiEditor.timeline.TimelineLayout;
import com.openmason.main.systems.uiEditor.timeline.TimelineSession;
import org.junit.jupiter.api.Test;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;

import static com.openmason.main.systems.uiEditor.UiDocFixtures.d;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.f;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.i;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.json;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.on;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.parts;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.words;

/**
 * The numbers of the canvas and the timeline ({@code *.maths}; {@link UiDocFixtures}); ctest {@code editor_uidoc_replay_maths}. Boxes are
 * [left, top, right, bottom], a handle is its place among the eight.
 */
class UiDocMathsFixtureTest {

    @Test
    void theNumbersAreTheSame() throws Exception {
        UiDocFixtures.answerAll(".maths", () -> UiDocMathsFixtureTest::answer);
    }

    private static String answer(String line) throws Exception {
        List<String> s = words(line);
        return switch (s.get(0)) {
            case "view" -> view(parts(s, 1));
            case "handle" -> {
                Box b = box(json(s.get(1)));
                ResizeHandle h = ResizeHandle.hit(b.l(), b.t(), b.r(), b.b(), f(s.get(2)), f(s.get(3)), f(s.get(4)));
                yield h == null ? "none" : h.ordinal() + " " + h.x(b.l(), b.r()) + " " + h.y(b.t(), b.b());
            }
            case "resized" -> told(ResizeMath.resized(box(json(s.get(1))), handle(s.get(2)), f(s.get(3)), f(s.get(4))));
            case "resizestyle" -> told(ResizeMath.resizeStyle(box(json(s.get(1))), box(json(s.get(2))), handle(s.get(3)), f(s.get(4)), on(s.get(5)), f(s.get(6)), f(s.get(7))));
            case "movestyle" -> told(ResizeMath.moveStyle(f(s.get(1)), f(s.get(2)), f(s.get(3)), f(s.get(4)), f(s.get(5))));
            case "snapmove" -> told(SnapEngine.move(box(json(s.get(1))), f(s.get(2)), f(s.get(3)), boxes(s.get(4)), settings(s, 5)));
            case "snapresize" -> told(SnapEngine.resize(box(json(s.get(1))), handle(s.get(2)), f(s.get(3)), f(s.get(4)), boxes(s.get(5)), settings(s, 6)));
            case "align" -> align(s);
            case "boxes" -> {
                Box a = box(json(s.get(1))), b = box(json(s.get(2)));
                yield told(a.union(b)) + " " + a.intersects(b) + " " + a.contains(f(s.get(3)), f(s.get(4))) + " " + told(Box.spanning(a.l(), a.t(), b.l(), b.t())) + " " + a.cx() + " " + a.cy();
            }

            case "layout" -> {
                TimelineLayout t = new TimelineLayout(f(s.get(1)), f(s.get(2)), f(s.get(3)), f(s.get(4)), f(s.get(5)));
                StringBuilder out = new StringBuilder(t.visibleStart() + " " + t.visibleEnd() + " " + t.visibleLength());
                for (JsonNode n : json(s.get(6))) {
                    float v = n.floatValue();
                    out.append(' ').append(t.timeToX(v)).append(' ').append(t.xToTime(v)).append(' ').append(t.deltaXToDeltaTime(v)).append(' ').append(t.isTimeVisible(v));
                }
                yield out.toString();
            }
            case "zoom" -> TimelineLayout.clampZoom(f(s.get(1))) + " " + TimelineLayout.clampScroll(f(s.get(2)), f(s.get(1)), f(s.get(3)));
            case "anchor" -> "" + TimelineLayout.scrollForZoomAnchor(f(s.get(1)), f(s.get(2)), f(s.get(3)), f(s.get(4)), f(s.get(5)), f(s.get(6)));
            case "frame" -> TimelineLayout.snap(f(s.get(1)), f(s.get(2))) + " " + TimelineSession.snap(d(s.get(1)), d(s.get(2)));
            case "seconds" -> ClipEdits.round(d(s.get(1))) + " " + ClipEdits.format(d(s.get(1)));
            default -> throw new AssertionError("what is " + s.get(0));
        };
    }

    private static Box box(JsonNode b) {
        return new Box(b.get(0).floatValue(), b.get(1).floatValue(), b.get(2).floatValue(), b.get(3).floatValue());
    }

    private static List<Box> boxes(String s) {
        List<Box> out = new ArrayList<>();
        json(s).forEach(b -> out.add(box(b)));
        return out;
    }

    private static ResizeHandle handle(String s) {
        return ResizeHandle.values()[i(s)];
    }

    private static SnapEngine.Settings settings(List<String> s, int from) {
        return new SnapEngine.Settings(on(s.get(from)), on(s.get(from + 1)), f(s.get(from + 2)), f(s.get(from + 3)));
    }

    private static String told(Box b) {
        return b.l() + " " + b.t() + " " + b.r() + " " + b.b();
    }

    private static String told(Map<String, UiValue> style) {
        List<String> out = new ArrayList<>();
        style.forEach((property, value) -> out.add(property + " " + (value instanceof UiValue.Num n ? n.value() : value)));
        return String.join(" ", out);
    }

    private static String told(SnapEngine.Result r) {
        StringBuilder out = new StringBuilder(r.dx() + " " + r.dy());
        for (SnapEngine.Guide g : r.guides()) out.append(g.vertical() ? " | x " : " | y ").append(g.pos()).append(' ').append(g.from()).append(' ').append(g.to());
        return out.toString();
    }

    /** what [[key, box, left, top], ...] parent or null, scale */
    private static String align(List<String> s) {
        List<AlignDistribute.Item> items = new ArrayList<>();
        for (JsonNode n : json(s.get(2))) items.add(new AlignDistribute.Item(n.get(0).asText(), box(n.get(1)), n.get(2).floatValue(), n.get(3).floatValue()));
        List<String> out = new ArrayList<>();
        for (AlignDistribute.Placement p : AlignDistribute.apply(AlignDistribute.Op.values()[i(s.get(1))], items, s.get(3).equals("null") ? null : box(json(s.get(3))), f(s.get(4)))) {
            out.add(p.key() + " " + p.left() + " " + p.top());
        }
        return out.isEmpty() ? "nothing" : String.join(" ", out);
    }

    /** The view after the steps, with where (10, 20) of the frame is on the screen, (30, 40) of the screen in the frame, and the stops around its zoom. */
    private static String view(List<List<String>> steps) {
        CanvasTransform t = new CanvasTransform();
        for (List<String> s : steps) {
            switch (s.get(0)) {
                case "set" -> t.set(f(s.get(1)), f(s.get(2)), f(s.get(3)));
                case "origin" -> t.setOrigin(f(s.get(1)), f(s.get(2)));
                case "pan" -> t.panBy(f(s.get(1)), f(s.get(2)));
                case "at" -> t.zoomAt(f(s.get(1)), f(s.get(2)), f(s.get(3)));
                case "step" -> t.zoomAt(t.step(i(s.get(1))), f(s.get(2)), f(s.get(3)));
                case "fit" -> t.fit(f(s.get(1)), f(s.get(2)), f(s.get(3)), f(s.get(4)), f(s.get(5)), f(s.get(6)), f(s.get(7)), f(s.get(8)));
                default -> throw new AssertionError("what is " + s.get(0));
            }
        }
        return t.zoom() + " " + t.panX() + " " + t.panY() + " " + t.toScreenX(10) + " " + t.toScreenY(20) + " " + t.toFrameX(30) + " " + t.toFrameY(40) + " " + t.step(1) + " " + t.step(-1);
    }
}
