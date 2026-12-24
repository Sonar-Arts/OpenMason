package com.openmason.engine.settings;

import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

import static com.openmason.engine.settings.SettingSpec.*;
import static org.junit.jupiter.api.Assertions.*;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The settings store (#138) through its Java binding; its rules are covered by cenda/tests/settings_test.cpp. */
class SettingsStoreTest {

    @TempDir
    Path dir;

    private SettingsStore store;
    private Setting<Boolean> music;
    private Setting<Integer> fps;
    private Setting<Float> volume;
    private Setting<String> filter, player, look;
    private Setting<Map<String, List<String>>> keys;

    @BeforeEach
    void declare() {
        assumeTrue(SettingsStore.isAvailable(), SettingsStore::unavailableReason);
        store = new SettingsStore();
        music = store.add(bool("music", true));
        fps = store.add(integer("fps", 240).range(30, 260).step(10));
        volume = store.add(number("volume", 0.6f).range(0, 1));
        filter = store.add(choice("filter", "off", List.of("off", "fxaa")).ignoringCase());
        player = store.add(text("player", "Player").required());
        look = store.add(optionalText("look"));
        keys = store.add(lists("keys").omittedByDefault());
    }

    @Test
    void everySettingStartsAtItsDefault() {
        assertEquals(List.of(true, 240, 0.6f, "off", "Player"),
            List.of(music.get(), fps.get(), volume.get(), filter.get(), player.get()));
        assertNull(look.get());
        assertEquals(Map.of(), keys.get());
        assertSame(fps, store.setting("fps"));
        assertNull(store.setting("nope"));
    }

    @Test
    void valuesFollowTheirRule() {
        assertTrue(fps.set(9999));
        assertEquals(260, fps.get());
        assertFalse(fps.set(9999), "the same value again");
        assertTrue(fps.set(64));
        assertEquals(60, fps.get());
        assertTrue(volume.set(-1f));
        assertFalse(volume.set(Float.NaN));
        assertEquals(0f, volume.get());
        assertTrue(filter.set("FXAA"));
        assertEquals("fxaa", filter.get());
        assertTrue(filter.set(null));
        assertEquals("off", filter.get());
        player.set("Zoë");
        assertEquals("Zoë", player.get());
        player.set(" ");
        assertEquals("Player", player.get());
        look.set("{}");
        assertEquals("{}", look.get());
        look.set("");
        assertNull(look.get());
        Map<String, List<String>> bound = Map.of("ui.submit", List.of("key:69", "pad:0"));
        assertTrue(keys.set(bound));
        assertEquals(bound, keys.get());
        assertThrows(UnsupportedOperationException.class, () -> keys.get().clear());
        assertTrue(keys.reset());
        assertEquals(Map.of(), keys.get());
    }

    @Test
    void problemsAreToldWithoutChangingAnything() {
        assertEquals("must be between 30 and 260", fps.problem(1));
        assertNull(fps.problem(64));
        assertEquals("must be one of off, fxaa", filter.problem("msaa"));
        assertEquals(240, fps.get());
    }

    @Test
    void listenersHearOfChangesOnly() {
        List<Object> heard = new ArrayList<>();
        fps.onChange(heard::add);
        filter.onChange(heard::add);
        fps.set(240);
        filter.set("nope");
        assertEquals(List.of(), heard);
        fps.set(100);
        filter.set("fxaa");
        fps.reset();
        assertEquals(List.of(100, "fxaa", 240), heard);
    }

    /** A listener of the first setting already sees the last one of the file. */
    @Test
    void aFileLandsBeforeAnyoneHearsOfIt() throws IOException {
        List<Object> heard = new ArrayList<>();
        music.onChange(on -> heard.add(on + " " + fps.get() + " " + player.get()));
        volume.onChange(heard::add);
        store.loadJson("{\"music\": false, \"fps\": 50, \"player\": \"Ada\", \"volume\": 0.6}");
        assertEquals(List.of("false 50 Ada"), heard);
    }

    @Test
    void theFileComesBackAsItWasWritten() throws IOException {
        Path file = dir.resolve("sëttings.json");
        assertFalse(store.load(file), "no file yet");
        List<String> saves = new ArrayList<>();
        store.onSave(() -> saves.add(Files.exists(file) ? "written" : "missing"));
        fps.set(90);
        look.set("line\nbreak");
        keys.set(Map.of("a", List.of("b")));
        store.save(file);
        assertEquals(List.of("written"), saves);
        assertEquals(store.toJson(), Files.readString(file));

        String written = store.toJson();
        declare();
        assertTrue(store.load(file));
        assertEquals(written, store.toJson());
        assertEquals("line\nbreak", look.get());
        assertEquals(Map.of("a", List.of("b")), keys.get());
    }

    @Test
    void badFilesChangeNothingAndBadValuesOnlyThemselves() throws IOException {
        Path file = dir.resolve("settings.json");
        for (String bad : List.of("", "[1]", "{\"fps\": 50,")) {
            Files.writeString(file, bad);
            assertThrows(IOException.class, () -> store.load(file), bad);
        }
        assertThrows(IOException.class, () -> store.load(dir));
        assertThrows(IOException.class, () -> store.save(dir.resolve("no/settings.json")));
        assertEquals(240, fps.get());
        store.loadJson("{\"fps\": \"fast\", \"volume\": 7, \"music\": false, \"unknown\": 1}");
        assertEquals(240, fps.get());
        assertEquals(1f, volume.get());
        assertFalse(music.get());
        assertFalse(store.toJson().contains("unknown"));
    }

    @Test
    void retiredSettingsAreReadButNotWritten() throws IOException {
        Setting<String> hat = store.add(optionalText("hat").retired());
        store.loadJson("{\"hat\": \"TOP\"}");
        assertEquals("TOP", hat.get());
        assertFalse(store.toJson().contains("hat"));
    }

    @Test
    void badDeclarationsAreRefused() {
        assertThrows(IllegalArgumentException.class, () -> store.add(bool("fps", true)));
        assertThrows(IllegalArgumentException.class, () -> store.add(choice("x", "c", List.of("a", "b"))));
    }
}
