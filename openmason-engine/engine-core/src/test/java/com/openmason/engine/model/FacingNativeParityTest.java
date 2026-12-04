package com.openmason.engine.model;

import com.openmason.engine.cenda.CendaKernels;
import com.openmason.engine.nav.CendaNav;
import org.junit.jupiter.api.Test;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * {@link Facing} is the Java mirror of Cenda's cardinal facing table ({@code cenda/nav.h} {@code cn_facing_*}):
 * the pure-Java part pins the model standard, the native part checks every constant and function against the
 * library's exports (skipped without the Cenda library, like the other native-gated tests).
 */
class FacingNativeParityTest {

    private static final int CN_OK = 0;
    private static final int CN_ERR_ARG = -1;

    @Test
    void theTableIsTheModelStandard() {
        assertEquals(java.util.List.of(Facing.NORTH, Facing.WEST, Facing.SOUTH, Facing.EAST),
                java.util.List.of(Facing.values()), "ordinal = quarter turns");
        int[][] steps = {{0, -1}, {-1, 0}, {0, 1}, {1, 0}};
        for (Facing f : Facing.values()) {
            assertEquals(f.ordinal(), f.quarterTurns());
            assertEquals(steps[f.ordinal()][0], f.dx());
            assertEquals(steps[f.ordinal()][1], f.dz());
            assertEquals(90f * f.quarterTurns(), f.yawDegrees());
            // The model yaw of the facing is the model-facing rule toward its step, reduced to [0, 360).
            assertEquals(ModelFacing.yawToward(f.dx(), f.dz()) % 360f, f.yawDegrees(), 1e-4f);
            // ... and that yaw turns the -Z front exactly onto the step.
            org.joml.Vector3f fwd = ModelFacing.forward(f.yawDegrees(), new org.joml.Vector3f());
            assertEquals(f.dx(), fwd.x, 1e-6f);
            assertEquals(f.dz(), fwd.z, 1e-6f);
            assertSame(f, Facing.fromLook(f.dx(), f.dz()));
            assertSame(f, Facing.ofQuarterTurns(f.quarterTurns() + 8));
            assertSame(f, f.opposite().opposite());
            assertEquals(-f.dx(), f.opposite().dx());
            assertEquals(-f.dz(), f.opposite().dz());
        }
        assertSame(Facing.EAST, Facing.ofQuarterTurns(-1));
        assertSame(Facing.SOUTH, Facing.parse(" south ", Facing.NORTH));
        assertSame(Facing.WEST, Facing.parse("nope", Facing.WEST));
        assertNull(Facing.parse(null, null));
        assertSame(Facing.EAST, Facing.fromCameraYaw(0f));
        assertSame(Facing.SOUTH, Facing.fromCameraYaw(90f));
        assertSame(Facing.WEST, Facing.fromCameraYaw(180f));
        assertSame(Facing.NORTH, Facing.fromCameraYaw(270f));
        assertSame(Facing.NORTH, Facing.fromLook(0f, 0f));
        assertSame(Facing.SOUTH, Facing.fromLook(1f, 1f), "a tie goes to the Z axis");
    }

    @Test
    void everyConstantAndFunctionEqualsTheNativeTable() throws Throwable {
        assumeTrue(CendaNav.isAvailable(), () -> "Cenda navigation: " + CendaNav.unavailableReason());
        SymbolLookup lib = SymbolLookup.libraryLookup(CendaKernels.libraryPath().orElseThrow(), Arena.global());
        Linker linker = Linker.nativeLinker();
        ValueLayout.OfInt i32 = ValueLayout.JAVA_INT;
        ValueLayout.OfFloat f32 = ValueLayout.JAVA_FLOAT;
        MethodHandle step = linker.downcallHandle(lib.find("cn_facing_step").orElseThrow(),
                FunctionDescriptor.of(i32, i32, ValueLayout.ADDRESS, ValueLayout.ADDRESS));
        MethodHandle turns = linker.downcallHandle(lib.find("cn_facing_quarter_turns").orElseThrow(),
                FunctionDescriptor.of(i32, i32));
        MethodHandle ofTurns = linker.downcallHandle(lib.find("cn_facing_of_quarter_turns").orElseThrow(),
                FunctionDescriptor.of(i32, i32));
        MethodHandle opposite = linker.downcallHandle(lib.find("cn_facing_opposite").orElseThrow(),
                FunctionDescriptor.of(i32, i32));
        MethodHandle yaw = linker.downcallHandle(lib.find("cn_facing_yaw").orElseThrow(),
                FunctionDescriptor.of(f32, i32));
        MethodHandle fromLook = linker.downcallHandle(lib.find("cn_facing_from_look").orElseThrow(),
                FunctionDescriptor.of(i32, f32, f32));
        MethodHandle fromCameraYaw = linker.downcallHandle(lib.find("cn_facing_from_camera_yaw").orElseThrow(),
                FunctionDescriptor.of(i32, f32));

        try (Arena arena = Arena.ofConfined()) {
            MemorySegment dx = arena.allocate(i32);
            MemorySegment dz = arena.allocate(i32);
            for (Facing f : Facing.values()) {
                int id = f.ordinal();
                assertEquals(CN_OK, (int) step.invokeExact(id, dx, dz));
                assertEquals(f.dx(), dx.get(i32, 0), f + " dx");
                assertEquals(f.dz(), dz.get(i32, 0), f + " dz");
                assertEquals(f.quarterTurns(), (int) turns.invokeExact(id), f + " quarter turns");
                assertEquals(f.opposite().ordinal(), (int) opposite.invokeExact(id), f + " opposite");
                assertEquals(f.yawDegrees(), (float) yaw.invokeExact(id), f + " yaw");
            }
            assertEquals(CN_ERR_ARG, (int) step.invokeExact(4, dx, dz));
            assertEquals(CN_ERR_ARG, (int) turns.invokeExact(-1));
            assertEquals(CN_ERR_ARG, (int) opposite.invokeExact(4));
            assertTrue(Float.isNaN((float) yaw.invokeExact(4)));
        }
        for (int t = -9; t <= 9; t++) {
            assertEquals(Facing.ofQuarterTurns(t).ordinal(), (int) ofTurns.invokeExact(t), "turns " + t);
        }
        assertEquals(Facing.ofQuarterTurns(Integer.MIN_VALUE).ordinal(), (int) ofTurns.invokeExact(Integer.MIN_VALUE));

        float[] samples = {0f, 1f, -1f, 0.5f, -0.5f, 0.25f, 2f, -3f, 1e-6f, -1e-6f, Float.NaN};
        for (float x : samples) {
            for (float z : samples) {
                assertEquals(Facing.fromLook(x, z).ordinal(), (int) fromLook.invokeExact(x, z), "look " + x + ", " + z);
            }
        }
        // Camera yaws: every whole degree in [-720, 720] plus the exact diagonals' neighbours.
        for (int deg = -720; deg <= 720; deg++) {
            float y = deg;
            assertEquals(Facing.fromCameraYaw(y).ordinal(), (int) fromCameraYaw.invokeExact(y), "camera yaw " + y);
            float up = Math.nextUp(y + 0.5f);
            assertEquals(Facing.fromCameraYaw(up).ordinal(), (int) fromCameraYaw.invokeExact(up), "camera yaw " + up);
        }
    }
}
