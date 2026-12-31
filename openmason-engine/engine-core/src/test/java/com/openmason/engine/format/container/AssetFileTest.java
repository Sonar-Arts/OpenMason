package com.openmason.engine.format.container;

import com.openmason.engine.abi.ContainerAbi;
import com.openmason.engine.entity.model.EntityModelSource;
import com.openmason.engine.format.fx.FxDef;
import com.openmason.engine.format.fx.FxParamValue;
import com.openmason.engine.format.sound.SoundDef;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The binding: what crosses it, and who keeps a file alive. How files are read is tested natively (ctest {@code container}). */
class AssetFileTest {

    private static final String BEAST = """
            {"name": "BEAST", "model": "model.omo", "character": "bones", "sounds": "sounds/",
             "fields": {"version": "1", "id": "$id", "title": "$name", "model": "$model", "states": "$states", "looks": "$variants",
                        "sounds": "$sounds", "fx": "$fx", "bones": "$character", "sum": "$checksum"},
             "states": {"folder": "states/", "clip": "clip", "fields": {"name": "$name", "model": "$model", "clip": "$clip"}},
             "variants": {"folder": "looks/", "model": "model.omo", "fields": {"name": "$name", "model": "$model"}}}""";

    private static final String MANIFEST = """
            {"id": "game:wolf", "title": "W\\u00f6lf", "sum": "", "states": [{"name": "run", "clip": {"file": "r", "checksum": "", "loop": true}}, {"name": "sit"}],
             "looks": [{"name": "white", "model": {"file": "w", "checksum": ""}}, {"name": "same"}],
             "sounds": [{"event": "howl", "file": "h", "checksum": "0", "volume": 0.5}, {"event": "step", "resource": "/s.wav", "variation": false}],
             "fx": [{"event": "ambient", "fx": "game:dust", "offset": [0, 1, 2], "params": {"rate": 3, "wind": [1, 2, 3]}, "tintFromTexture": true}],
             "bones": {"file": "b", "checksum": ""}, "pack": {"size": 4}}""";

    @BeforeEach
    void library() {
        assumeTrue(ContainerAbi.API.available(), ContainerAbi.API.failure());
    }

    private static byte[] utf8(String s) {
        return s.getBytes(StandardCharsets.UTF_8);
    }

    private static byte[] zip(String... namesAndTexts) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(out)) {
            for (int i = 0; i < namesAndTexts.length; i += 2) {
                zip.putNextEntry(new ZipEntry(namesAndTexts[i]));
                zip.write(utf8(namesAndTexts[i + 1]));
                zip.closeEntry();
            }
        }
        return out.toByteArray();
    }

    private static AssetFile wolf() throws IOException {
        return AssetFormat.of(BEAST).read(zip("manifest.json", MANIFEST, "model.omo", "grey", "r", "running", "w", "white", "h", "awoo", "b", "bones"),
                "wolf", false);
    }

    @Test
    void aFileSaysWhatIsInIt() throws IOException {
        AssetFile wolf = wolf();
        assertEquals("game:wolf", wolf.id());
        assertEquals("W\u00f6lf", wolf.name());
        assertNull(wolf.type());
        assertTrue(wolf.isModel());
        assertArrayEquals(utf8("grey"), wolf.content().bytes());
        assertNull(wolf.mesh());
        assertArrayEquals(utf8("bones"), wolf.character().bytes());
        assertTrue(wolf.notes().contains("Checksum mismatch for h"), wolf.notes());

        assertEquals(List.of("run", "sit"), wolf.states().stream().map(AssetFile.State::name).toList());
        assertNull(wolf.defaultState());
        assertArrayEquals(utf8("running"), wolf.state("run").clip().bytes());
        assertTrue(wolf.state("run").clipLoops());
        assertNull(wolf.state("sit").clip());
        assertNull(wolf.state("fly"));
        assertEquals(List.of("white"), List.copyOf(wolf.variants().keySet()));

        assertEquals(List.of(new SoundDef("howl", "h", "0", null, 0.5f, 0.9f, 1.1f, true),
                new SoundDef("step", null, null, "/s.wav", 1f, 0.9f, 1.1f, false)), wolf.sounds().sounds());
        assertArrayEquals(utf8("awoo"), wolf.sample("h"));
        assertNull(wolf.sample("/s.wav"));
        assertEquals(List.of(new FxDef("ambient", "game:dust", 0, 1, 2,
                Map.of("rate", FxParamValue.scalar(3), "wind", FxParamValue.vector(1, 2, 3)), true)), wolf.fx().fx());
        assertEquals("4", wolf.json("/pack/size"));
        assertNull(wolf.json("/nothing"));
    }

    @Test
    void anEntityIsMadeOfIt() throws IOException {
        EntityModelSource source = EntityModelSource.of(wolf());
        assertEquals("game:wolf", source.objectId());
        assertArrayEquals(utf8("white"), source.variantModels().get("white"));
        assertArrayEquals(utf8("running"), source.stateClips().get("run"));
        assertFalse(source.stateClips().containsKey("sit"));
        assertArrayEquals(utf8("awoo"), source.soundBytes().get("h"));
        assertNotNull(source.character());
    }

    /** What a file handed out is good for as long as somebody has it. */
    @Test
    void anEntryKeepsItsFile() throws Exception {
        AssetFile.Entry clip = wolf().state("run").clip();
        for (int i = 0; i < 5; i++) {
            System.gc();
            Thread.sleep(10);
        }
        assertArrayEquals(utf8("running"), clip.bytes());
        assertTrue(clip.segment().isReadOnly());
    }

    @Test
    void whatIsWrongIsSaid() {
        assertTrue(assertThrows(IllegalArgumentException.class, () -> AssetFormat.of("{}")).getMessage().contains("needs name"));
        AssetFormat beast = AssetFormat.of(BEAST);
        for (byte[] junk : new byte[][]{{}, {1, 2, 3}}) {
            assertTrue(assertThrows(IOException.class, () -> beast.read(junk, "junk", false)).getMessage().startsWith("junk: "));
        }
        assertThrows(IOException.class, () -> beast.read(zip("manifest.json", MANIFEST, "model.omo", "grey"), "wolf", true));
    }
}
