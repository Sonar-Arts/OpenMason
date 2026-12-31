package com.openmason.engine.rendering.particles;

import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

import static org.junit.jupiter.api.Assertions.*;

/** The FX handles over {@code mfx_*}: what comes across, and what goes back. What effects do is ctest's. */
class FxSystemTest {

    private static final float DT = 1f / 60f;

    private static final String BEACON = """
            {"format": "openmason.fx", "version": 2, "id": "beacon", "author": "me", "system": {
              "effects": [{"name": "spark", "rate": 0, "lifetime": 0.1, "speed": 0},
                          {"name": "glow", "rate": 60, "lifetime": 100, "speed": 0, "spread": 0}],
              "emitters": [{"name": "main", "effect": "glow"}, {"name": "burst", "effect": "spark", "burst": 3, "duration": 0}],
              "parameters": [{"name": "power", "type": "float", "default": 2}, {"name": "push", "type": "vector", "default": [1, 2, 3]},
                             {"name": "tint", "type": "color", "default": [1, 0.5, 0.25, 1]}],
              "bindings": [{"parameter": "power", "target": "rate"}, {"parameter": "power", "target": "light_intensity"},
                           {"parameter": "push", "target": "offset"}],
              "events": [{"trigger": "death", "source": "burst", "forward": "gone"},
                         {"trigger": "custom", "source": "ring", "forward": "rang", "sound": "bell"}],
              "light": {"color": "#FF8000FF", "intensity": 3, "radius": 7},
              "sounds": [{"event": "bell", "resource": "/sounds/Bell.ogg", "volume": 0.5}, {"event": "hum", "resource": "/sounds/Hum.ogg"}],
              "cues": [{"trigger": "play", "sound": "hum", "volume": 0.25}]}}""";

    private static final String CONTAINER = """
            {"extension": ".gfx", "namespace": "game", "manifest": {"format": "game.fx", "id": "$objectId", "fx": "$id", "sum": "$checksum"}}""";

    @Test
    void aDocumentSaysWhatIsInIt() {
        FxSystem fx = TestFx.read(BEACON);
        assertEquals("beacon", fx.id());
        assertEquals("", fx.objectId());
        assertEquals("me", fx.author());
        assertTrue(fx.endless());
        assertEquals(List.of(new FxParameter("power", FxParameter.Type.FLOAT, 2, 0, 0, 0), new FxParameter("push", FxParameter.Type.VECTOR, 1, 2, 3, 0),
                new FxParameter("tint", FxParameter.Type.COLOR, 1, 0.5f, 0.25f, 1)), fx.parameters());
        assertNull(fx.parameter("nope"));
        assertSame(fx.effect("glow"), fx.emitterEffect("main"));
        assertEquals("spark", fx.emitterEffect("burst").name());
        assertNull(fx.emitterEffect("glow"));
        assertEquals("/sounds/Bell.ogg", fx.sounds().defsFor("bell").getFirst().resourcePath());
        assertEquals(0.5f, fx.sounds().defsFor("bell").getFirst().volume());
        assertNull(fx.soundFile("sounds/bell.ogg"));
    }

    @Test
    void itGoesThroughAFileAndAGamesContainer() throws IOException {
        FxSystem fx = TestFx.read(BEACON);
        assertEquals(fx.text(), FxSystem.read(fx.write(null)).text());
        FxSystem back = FxSystem.read(fx.write(CONTAINER), CONTAINER);
        assertEquals(fx.text(), back.text().replace("\"author\" : \"\"", "\"author\" : \"me\""), "a container without an author has none");
        assertEquals("game:beacon", back.objectId());
        IOException e = assertThrows(IOException.class, () -> FxSystem.read(fx.write(null), CONTAINER));
        assertTrue(e.getMessage().contains("'format' must be"), e.getMessage());
        assertThrows(IOException.class, () -> FxSystem.read(new byte[0]));
        assertThrows(IOException.class, () -> FxSystem.read("{ }".getBytes(StandardCharsets.UTF_8)));
        assertThrows(IllegalArgumentException.class, () -> FxSystem.preset("nope"));
    }

    @Test
    void anInstanceIsDrivenAndHeardOf() {
        FxSystem fx = TestFx.read(BEACON);
        ParticleSystem s = new ParticleSystem(1000);
        List<String> told = new ArrayList<>();
        try (FxWorld world = new FxWorld(s, 1)) {
            world.setHost(new FxHost() {
                @Override
                public void event(FxInstance i, String name, double x, double y, double z) {
                    told.add(name + "@" + x);
                }

                @Override
                public void sound(FxInstance i, String sound, double x, double y, double z, float volume) {
                    told.add(sound + "*" + volume);
                }
            });
            FxInstance inst = world.play(fx, 10, 0, 0);
            assertSame(fx, inst.system());
            assertNull(world.play(fx, 0, 0, 0), "one at a time here");
            assertEquals(1, world.playsRefusedTotal());
            inst.setParam("power", 1f).setParam("push", 0, 0, 5).setParamColor("tint", 0x80000000);
            assertEquals(0x80 / 255f, inst.param("tint"));
            assertThrows(IllegalArgumentException.class, () -> inst.setParam("tint", 1f), "type is checked");
            assertThrows(IllegalArgumentException.class, () -> inst.setParam("nope", 1f));
            assertTrue(inst.raise("ring"));
            assertFalse(inst.raise("gone"), "a particle's event is nobody's to raise");
            for (int i = 0; i < 60; i++) world.update(DT);
            assertEquals(List.of("hum*0.25", "rang@10.0", "bell*1.0", "gone@10.0", "gone@10.0", "gone@10.0"), told);
            assertEquals(60, inst.liveParticles(), 1);
            assertEquals(1.0, inst.time(), 1e-6);
            assertEquals(5.0, s.worldZ(0));
            float[] light = new float[2];
            world.forEachLight((i, x, y, z, r, g, b, intensity, radius) -> {
                assertSame(inst, i);
                light[0] = intensity;
                light[1] = radius;
            });
            assertArrayEquals(new float[]{3f, 7f}, light);
            inst.stop(0f);
            assertTrue(inst.isStopping() && inst.isAlive());
            s.clearParticles();
            assertFalse(inst.isAlive());
            inst.release();
            world.update(DT);
            assertEquals(0, world.instanceCount());
            assertThrows(IllegalStateException.class, () -> inst.move(0, 0, 0), "released and recycled");
        }
    }

    @Test
    void effectsAreThrownAndHungOnEmitters() {
        FxSystem fx = TestFx.read(BEACON);
        ParticleSystem s = new ParticleSystem(1000);
        ParticleEffect glow = fx.effect("glow"), spark = fx.effect("spark");
        assertEquals(7, s.burst(glow, 1, 2, 3, 7));
        assertEquals(2, s.burst(spark, 0, 0, 0, 0, 1, 0, 2, 0xFF0000FF));
        assertEquals(7, s.liveCount(glow));
        assertEquals(2, s.liveCount(spark));
        s.setAnchor(1, 2, 3);
        assertEquals(1.0, s.worldX(0));
        ParticleEmitter e = s.createEmitter(glow, 0, 0, 0).setRateScale(2f).setDuration(0.5f, true);
        for (int i = 0; i < 60; i++) s.update(DT);
        assertTrue(e.isRemoved());
        assertEquals(7 + 60, s.liveCount(glow), 1);
        assertEquals(0, s.liveCount(spark));
        // A collider that throws does so once the step is over.
        s.setCollider((x, y, z) -> { throw new IllegalStateException("no world"); });
        s.burst(FxSystem.presetEffect("debris"), 0, 0, 0, 1);
        assertEquals("no world", assertThrows(IllegalStateException.class, () -> s.update(DT)).getMessage());
        assertThrows(IllegalArgumentException.class, () -> new ParticleSystem(0));
    }
}
