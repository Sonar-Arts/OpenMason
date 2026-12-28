package com.openmason.engine.rendering.lighting;

import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.PaddingLayout;
import java.lang.foreign.StructLayout;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeSet;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The Java binding of {@code mason/lights.h} (OpenMason #131) against the header itself: every {@code MLT_*}
 * constant has its Java mirror with the same value, and every struct's members sit at the offsets natural C
 * alignment gives them (recomputed here from the header's text, 64-bit pointers). The handshake and a few documented
 * values run only when the native library is present.
 */
class MasonLightsLayoutTest {

    private static final Path HEADER = Path.of("../cenda/native/kernels/include/mason/lights.h");

    private static String header() throws IOException {
        assumeTrue(Files.exists(HEADER), "the Cenda sources are not next to this module");
        return Files.readString(HEADER).replaceAll("(?s)/\\*.*?\\*/", " ").replaceAll("//[^\n]*", " ");
    }

    /** {@code #define MLT_*} values and {@code MLT_* = n} enum constants, evaluated (number, or NAME * n). */
    private static Map<String, Double> constants(String text) {
        Map<String, String> raw = new LinkedHashMap<>();
        Matcher define = Pattern.compile("(?m)^\\s*#define\\s+(MLT_\\w+)\\s+(.+?)\\s*$").matcher(text);
        while (define.find()) raw.put(define.group(1), define.group(2));
        Matcher enumerator = Pattern.compile("(MLT_\\w+)\\s*=\\s*(-?\\d+)u?\\s*[,}\\n]").matcher(text);
        while (enumerator.find()) raw.put(enumerator.group(1), enumerator.group(2));
        Map<String, Double> values = new LinkedHashMap<>();
        for (String name : raw.keySet()) values.put(name, evaluate(raw.get(name), raw));
        return values;
    }

    private static double evaluate(String expr, Map<String, String> raw) {
        String e = expr.trim();
        while (e.startsWith("(") && e.endsWith(")")) e = e.substring(1, e.length() - 1).trim();
        Matcher product = Pattern.compile("(\\w+)\\s*\\*\\s*(\\w+)").matcher(e);
        if (product.matches()) return evaluate(product.group(1), raw) * evaluate(product.group(2), raw);
        if (raw.containsKey(e)) return evaluate(raw.get(e), raw);
        return Double.parseDouble(e.replaceAll("[uUfF]$", ""));
    }

    private record Member(String name, long offset, long size) {
    }

    private record CStruct(String name, List<Member> members, long size) {
    }

    /** Every {@code typedef struct x { ... } x;} with natural alignment (64-bit pointers). */
    private static Map<String, CStruct> structs(String text, Map<String, Double> constants) {
        Map<String, CStruct> out = new LinkedHashMap<>();
        Matcher struct = Pattern.compile("(?s)typedef\\s+struct\\s+(\\w+)\\s*\\{(.*?)}\\s*(\\w+)\\s*;").matcher(text);
        Pattern field = Pattern.compile("(?:const\\s+)?(\\w+)\\s*(\\*)?\\s*(\\w+)\\s*(?:\\[\\s*(\\w+)\\s*])?");
        while (struct.find()) {
            List<Member> members = new ArrayList<>();
            long offset = 0, align = 1;
            for (String decl : struct.group(2).split(";")) {
                String d = decl.trim();
                if (d.isEmpty()) continue;
                Matcher f = field.matcher(d);
                assertTrue(f.matches(), "unparsed member of " + struct.group(1) + ": " + d);
                long scalar = f.group(2) != null ? 8 : switch (f.group(1)) {
                    case "int32_t", "uint32_t", "float" -> 4;
                    case "int64_t", "uint64_t", "double" -> 8;
                    case "uint8_t", "int8_t" -> 1;
                    default -> throw new AssertionError("unknown C type " + f.group(1) + " in " + struct.group(1));
                };
                long count = 1;
                if (f.group(4) != null) {
                    String dim = f.group(4);
                    count = dim.matches("\\d+") ? Long.parseLong(dim) : Math.round(constants.get(dim));
                }
                offset = (offset + scalar - 1) / scalar * scalar;
                members.add(new Member(f.group(3), offset, scalar * count));
                offset += scalar * count;
                align = Math.max(align, scalar);
            }
            long size = (offset + align - 1) / align * align;
            out.put(struct.group(3), new CStruct(struct.group(3), members, size));
        }
        return out;
    }

    /** The Java mirror of every header constant. */
    private static Map<String, Double> javaConstants() {
        Map<String, Double> m = new LinkedHashMap<>();
        m.put("MLT_ABI_VERSION", (double) MasonLights.EXPECTED_ABI);
        m.put("MLT_OK", (double) MasonLights.OK);
        m.put("MLT_ERR_ARG", (double) MasonLights.ERR_ARG);
        m.put("MLT_ERR_STATE", (double) MasonLights.ERR_STATE);
        m.put("MLT_ERR_GL", (double) MasonLights.ERR_GL);
        m.put("MLT_ERR_ALLOC", (double) MasonLights.ERR_ALLOC);
        m.put("MLT_MAX_NEAR", (double) MasonLights.MAX_NEAR);
        m.put("MLT_MAX_FAR", (double) MasonLights.MAX_FAR);
        m.put("MLT_FAR_GRID_X", (double) MasonLights.FAR_GRID_X);
        m.put("MLT_FAR_GRID_Y", (double) MasonLights.FAR_GRID_Y);
        m.put("MLT_FAR_GRID_Z", (double) MasonLights.FAR_GRID_Z);
        m.put("MLT_FAR_GRID_CELLS", (double) MasonLights.FAR_GRID_CELLS);
        m.put("MLT_SHADOW_FACES", (double) MasonLights.SHADOW_FACES);
        m.put("MLT_INDIRECT_SIZE", (double) MasonLights.INDIRECT_SIZE);
        m.put("MLT_INDIRECT_GRID", (double) MasonLights.INDIRECT_GRID);
        m.put("MLT_MAX_CASCADES", (double) MasonLights.MAX_CASCADES);
        m.put("MLT_CANDIDATE_LOCAL", (double) MasonLights.CANDIDATE_LOCAL);
        m.put("MLT_BLOCK_VEC4S", (double) MasonLights.BLOCK_VEC4S);
        m.put("MLT_BLOCK_FLOATS", (double) MasonLights.BLOCK_FLOATS);
        m.put("MLT_CELL_OPEN", (double) MasonLights.CELL_OPEN);
        m.put("MLT_CELL_SOLID", (double) MasonLights.CELL_SOLID);
        m.put("MLT_CELL_UNKNOWN", (double) MasonLights.CELL_UNKNOWN);
        m.put("MLT_INDIRECT_REFLECTANCE", (double) MasonLights.INDIRECT_REFLECTANCE);
        m.put("MLT_INDIRECT_STEP_TRANSMISSION", (double) MasonLights.INDIRECT_STEP_TRANSMISSION);
        m.put("MLT_INDIRECT_SPREAD_STEPS", (double) MasonLights.INDIRECT_SPREAD_STEPS);
        return m;
    }

    @Test
    void everyHeaderConstantHasItsJavaMirror() throws IOException {
        Map<String, Double> header = constants(header());
        Map<String, Double> java = javaConstants();
        assertTrue(header.size() >= 15, "the header's constants were found: " + header.keySet());
        assertEquals(new TreeSet<>(header.keySet()), new TreeSet<>(java.keySet()),
            "the binding mirrors exactly the header's MLT_* constants");
        for (Map.Entry<String, Double> e : header.entrySet()) {
            assertEquals((float) (double) e.getValue(), (float) (double) java.get(e.getKey()), e.getKey());
        }
        assertEquals(MasonLights.INDIRECT_SIZE * MasonLights.INDIRECT_SIZE * MasonLights.INDIRECT_SIZE,
            MasonLights.INDIRECT_CELLS);
    }

    @Test
    void everyStructMatchesItsNaturalCLayout() throws IOException {
        String text = header();
        Map<String, CStruct> c = structs(text, constants(text));
        assertFalse(c.isEmpty(), "the header's structs were found");
        Map<String, StructLayout> java = new LinkedHashMap<>();
        for (StructLayout layout : MasonLights.STRUCTS) java.put(layout.name().orElseThrow(), layout);
        assertEquals(new TreeSet<>(c.keySet()), new TreeSet<>(java.keySet()), "the binding lays out every struct");
        for (CStruct struct : c.values()) {
            StructLayout layout = java.get(struct.name());
            assertEquals(struct.size(), layout.byteSize(), "sizeof(" + struct.name() + ")");
            List<Member> members = new ArrayList<>();
            long offset = 0;
            for (MemoryLayout m : layout.memberLayouts()) {
                if (!(m instanceof PaddingLayout)) {
                    members.add(new Member(m.name().orElseThrow(), offset, m.byteSize()));
                }
                offset += m.byteSize();
            }
            assertEquals(struct.members(), members, struct.name() + " members (name, offset, size)");
        }
    }

    @Test
    void theStructSizesTheHeaderStates() {
        assertEquals(56, MasonLights.CANDIDATE.byteSize());
        assertEquals(16, MasonLights.SELECTION.byteSize());
        assertEquals(56, MasonLights.LIGHT.byteSize());
        assertEquals(40, MasonLights.LIGHTS_FRAME.byteSize());
        assertEquals(8, MasonLights.PUBLISHED.byteSize());
        assertEquals(32, MasonLights.PSHADOW_CUBE.byteSize());
        assertEquals(32, MasonLights.PSHADOW_CASTER.byteSize());
        assertEquals(224, MasonLights.PSHADOW_VIEW.byteSize());
    }

    private static void requireNative() {
        assumeTrue(MasonLights.isAvailable(), () -> "Mason lights unavailable: " + MasonLights.unavailableReason());
    }

    /** Native from here on: the handshake and the values the header documents (skipped without the library). */
    @Test
    void theHandshakeAndTheDocumentedDefaults() {
        requireNative();
        assertEquals(MasonLights.EXPECTED_ABI, MasonLights.abiVersion());
        assertEquals(new MasonLights.SelectSettings(16, 1008, 64f), MasonLights.SelectSettings.defaults());
        MasonLights.SunSettings sun = MasonLights.SunSettings.defaults();
        assertEquals(3, sun.cascades());
        assertArrayEquals(new int[]{1, 2, 4}, java.util.Arrays.copyOf(sun.interval(), 3));
        assertArrayEquals(new int[]{0, 1, 2}, java.util.Arrays.copyOf(sun.phase(), 3));
        assertEquals(0.05f, sun.staleMoveFraction(), 1e-6f);
        assertEquals(1f, sun.staleMoveMin(), 1e-6f);
        assertEquals(0.999f, sun.staleTurnDot(), 1e-6f);
        assertEquals(0.02f, sun.fadeStart(), 1e-6f);
        assertEquals(0.10f, sun.fadeRange(), 1e-6f);
        assertEquals(0.99f, sun.keyJumpDot(), 1e-6f);
        assertNotNull(MasonLights.PointShadowSettings.defaults());
    }

    @Test
    void thePulseIsEasedAndTheIntensityStartsAtItsFloor() {
        requireNative();
        assertEquals(0f, MasonLights.pulse(0f, 2f));
        assertEquals(1f, MasonLights.pulse(1f, 2f));
        assertEquals(0.25f, MasonLights.intensity(0f, 2f, 0.25f));
        assertEquals(1f, MasonLights.intensity(1f, 2f, 0.25f));
    }

    @Test
    void selectionIsNearestFirstAndCrossesTheBoundaryIntact() {
        requireNative();
        try (MasonLights.Selector selector = MasonLights.Selector.create()) {
            selector.add(3, 0, 0, 0, 0, 0, 0, 0);
            selector.add(1, 0, 0, 0, 0, 0, 0, 0);
            selector.add(0, 2, 0, 0, 0, 0, 0, 0);
            int n = selector.select(MasonLights.SelectSettings.defaults(), 0, 0, 0, 0);
            assertEquals(3, n);
            assertEquals(1, selector.candidate(0));
            assertEquals(2, selector.candidate(1));
            assertEquals(0, selector.candidate(2));
            assertEquals(1f, selector.distanceSq(0));
            assertEquals(4f, selector.distanceSq(1));
            assertEquals(9f, selector.distanceSq(2));
            assertTrue(selector.near(0) && selector.near(1) && selector.near(2));
        }
    }

    @Test
    void aPackedNearLightLandsInItsRowsOfTheBlock() {
        requireNative();
        try (MasonLights.LightBuffer lights = MasonLights.LightBuffer.create()) {
            lights.add(10.5, 64, -3, 1f, 0.5f, 0.25f, 2f, 1f, 1f, 0f, false);
            float[] block = new float[MasonLights.BLOCK_FLOATS];
            MasonLights.pack(lights, 8, 0, 0, 12f, 3f, 0.1f, 0.6f, true, false, block);
            assertEquals(1, Float.floatToRawIntBits(block[0]), "header.x = near count");
            assertEquals(0, Float.floatToRawIntBits(block[1]), "header.y = far count");
            assertEquals(1, Float.floatToRawIntBits(block[2]), "header.z = shadows");
            assertEquals(0, Float.floatToRawIntBits(block[3]), "header.w = bounce");
            assertEquals(3f, block[4], "look.x = soft cap");
            assertEquals(0.1f, block[5], "look.y = night ambient");
            assertEquals(0.6f, block[6], "look.z = day ambient");
            assertArrayEquals(new float[]{2.5f, 64f, -3f, 12f}, java.util.Arrays.copyOfRange(block, 8, 12),
                "nearPos[0] = render position, radius");
            int nearColor = 8 + 4 * MasonLights.MAX_NEAR;
            assertArrayEquals(new float[]{2f, 1f, 0.5f}, java.util.Arrays.copyOfRange(block, nearColor, nearColor + 3),
                "nearColor[0] = color * peak * intensity");
            assertEquals(0, lights.slot(0));
            assertEquals(0f, lights.pulse(0));
        }
    }
}
