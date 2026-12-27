package com.openmason.main.systems.mcp;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.rendering.debug.DebugDraw;
import com.openmason.engine.rendering.debug.DebugStyle;
import org.joml.Matrix4f;
import org.joml.Vector3d;
import org.joml.Vector3f;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;

/** The shapes {@code viewport_debug_draw} takes, read into calls on the viewport's {@link DebugDraw}. */
final class DebugShapes {

    private DebugShapes() {
    }

    /** Terse: every listed tool costs its schema in each session's context. */
    static JsonNode schema(ObjectMapper mapper) {
        return McpSchema.of(mapper)
                .arr("shapes", "object", "Each {type, ..}: path {points: flat [x,y,z,..], closed}, points {points}, "
                        + "box {min, max}, sphere {center, radius}, circle {center, radius, normal=up}, camera {eye, "
                        + "target, fov=70, aspect=16/9, near=0.1, far=10}; all: color [r,g,b,a] 0-255, width px, "
                        + "seconds (default until clear), through (seen through the model)")
                .bool("clear", "Drop the earlier shapes first")
                .build();
    }

    /** Reads all of them before any is drawn, so a bad one adds nothing. */
    static List<Consumer<DebugDraw>> read(JsonNode shapes) {
        List<Consumer<DebugDraw>> out = new ArrayList<>();
        if (shapes == null || shapes.isNull()) return out;
        if (!shapes.isArray()) throw new IllegalArgumentException("shapes must be an array");
        for (int i = 0; i < shapes.size(); i++) {
            try {
                out.add(shape(shapes.get(i)));
            } catch (IllegalArgumentException e) {
                throw new IllegalArgumentException("shapes[" + i + "]: " + e.getMessage(), e);
            }
        }
        return out;
    }

    private static Consumer<DebugDraw> shape(JsonNode s) {
        String type = McpArgs.reqString(s, "type");
        DebugStyle style = style(s, type.equals("points") ? 8f : 2f);
        return switch (type) {
            case "path" -> {
                double[] p = points(s, 2);
                boolean closed = McpArgs.optBool(s, "closed", false);
                yield debug -> debug.path(p, closed, style);
            }
            case "points" -> {
                double[] p = points(s, 1);
                yield debug -> {
                    for (int i = 0; i < p.length; i += 3) debug.point(p[i], p[i + 1], p[i + 2], style);
                };
            }
            case "box" -> {
                Vector3f a = McpArgs.reqVec3(s, "min"), b = McpArgs.reqVec3(s, "max");
                yield debug -> debug.box(a.x, a.y, a.z, b.x, b.y, b.z, style);
            }
            case "sphere" -> {
                Vector3f c = McpArgs.reqVec3(s, "center");
                float r = positive(s, "radius", null);
                yield debug -> debug.sphere(c.x, c.y, c.z, r, style);
            }
            case "circle" -> {
                Vector3f c = McpArgs.reqVec3(s, "center"), given = McpArgs.optVec3(s, "normal");
                Vector3f normal = given == null ? new Vector3f(0, 1, 0) : given;
                if (!(normal.length() > 0)) throw new IllegalArgumentException("normal must not be zero");
                float r = positive(s, "radius", null);
                yield debug -> debug.circle(c.x, c.y, c.z, normal, r, style);
            }
            case "camera" -> {
                Vector3f eye = McpArgs.reqVec3(s, "eye"), target = McpArgs.reqVec3(s, "target");
                Vector3f look = target.sub(eye, new Vector3f());
                if (!(look.length() > 0)) throw new IllegalArgumentException("eye and target must differ");
                float fov = positive(s, "fov", 70f), near = positive(s, "near", 0.1f), far = positive(s, "far", 10f);
                if (fov >= 180 || far <= near) throw new IllegalArgumentException("needs fov < 180 and near < far");
                boolean vertical = Math.abs(look.normalize().y) > 0.999f;
                Matrix4f viewProjection = new Matrix4f()
                        .perspective((float) Math.toRadians(fov), positive(s, "aspect", 16f / 9f), near, far)
                        .lookAlong(look, vertical ? new Vector3f(0, 0, 1) : new Vector3f(0, 1, 0));
                yield debug -> debug.frustum(viewProjection, new Vector3d(eye), style);
            }
            default -> throw new IllegalArgumentException("unknown type " + type);
        };
    }

    private static DebugStyle style(JsonNode s, float width) {
        int[] c = s.hasNonNull("color") ? McpArgs.reqRgba(s, "color") : new int[] {255, 153, 0, 255};
        Float seconds = McpArgs.optFloatBoxed(s, "seconds");
        if (seconds != null && !(seconds >= 0)) throw new IllegalArgumentException("seconds must not be negative");
        return new DebugStyle(c[0] / 255f, c[1] / 255f, c[2] / 255f, c[3] / 255f, positive(s, "width", width),
                seconds == null ? Float.POSITIVE_INFINITY : seconds, McpArgs.optBool(s, "through", false));
    }

    private static double[] points(JsonNode s, int least) {
        float[] p = McpArgs.optFloatArray(s, "points");
        if (p == null || p.length % 3 != 0 || p.length < least * 3) {
            throw new IllegalArgumentException("points needs [x,y,z] of at least " + least);
        }
        double[] out = new double[p.length];
        for (int i = 0; i < p.length; i++) out[i] = p[i];
        return out;
    }

    private static float positive(JsonNode s, String key, Float fallback) {
        Float v = McpArgs.optFloatBoxed(s, key);
        if (v == null) v = fallback;
        if (v == null) throw new IllegalArgumentException("missing " + key);
        if (!(v > 0) || Float.isInfinite(v)) throw new IllegalArgumentException(key + " must be above 0");
        return v;
    }
}
