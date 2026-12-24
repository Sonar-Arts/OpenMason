package com.openmason.engine.ui.data;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.settings.Setting;
import com.openmason.engine.settings.SettingSpec;
import com.openmason.engine.settings.SettingsStore;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.util.List;

import static org.junit.jupiter.api.Assertions.*;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** Settings (#138) as the data a UI document binds to. */
class SettingDataTest {

    private SettingsStore store;
    private Setting<Boolean> music;
    private Setting<Integer> fps;
    private Setting<Float> scale;
    private Setting<String> quality;

    @BeforeEach
    void declare() {
        assumeTrue(SettingsStore.isAvailable(), SettingsStore::unavailableReason);
        store = new SettingsStore();
        music = store.add(SettingSpec.bool("music", true));
        fps = store.add(SettingSpec.integer("fps", 240).range(30, 260));
        scale = store.add(SettingSpec.number("scale", 1f).range(0.1, 2));
        quality = store.add(SettingSpec.choice("quality", "LOW", List.of("LOW", "HIGH")));
    }

    @Test
    void schemaAndValuesFollowTheSetting() {
        assertEquals(List.of(DataType.bool(), DataType.integer(), DataType.number(), DataType.string()),
            List.of(SettingData.type(music), SettingData.type(fps), SettingData.type(scale), SettingData.type(quality)));
        scale.set(1.1f);
        assertEquals(UiValue.of(1.1), SettingData.read(scale), "not 1.100000023841858");
        assertEquals(UiValue.of(240), SettingData.read(fps));
        assertEquals(UiValue.TRUE, SettingData.read(music));
        assertEquals(UiValue.of("LOW"), SettingData.read(quality));
        assertThrows(IllegalArgumentException.class, () -> SettingData.type(store.add(SettingSpec.lists("keys"))));
    }

    @Test
    void whatADocumentWritesIsCheckedFirst() {
        assertNull(SettingData.problem(scale, UiValue.of(0.1)));
        assertEquals("must be between 0.1 and 2", SettingData.problem(scale, UiValue.of(0.05)));
        assertEquals("must be between 30 and 260", SettingData.problem(fps, UiValue.of(1)));
        assertEquals("must be one of LOW, HIGH", SettingData.problem(quality, UiValue.of("low")));
        assertEquals("must be between 30 and 260", SettingData.problem(fps, UiValue.of(4294967396.0)), "not 100 after an overflow");
        assertEquals("is too large", SettingData.problem(store.add(SettingSpec.integer("any", 0)), UiValue.of(3e9)));
        assertNotNull(SettingData.problem(fps, UiValue.of(60.5)));
        assertNotNull(SettingData.problem(fps, UiValue.of("60")));
        assertNotNull(SettingData.problem(music, UiValue.NULL));
    }

    @Test
    void writingReportsAChange() {
        assertTrue(SettingData.write(fps, UiValue.of(60)));
        assertFalse(SettingData.write(fps, UiValue.of(60)));
        assertTrue(SettingData.write(music, UiValue.FALSE));
        assertTrue(SettingData.write(quality, UiValue.of("HIGH")));
        assertTrue(SettingData.write(scale, UiValue.of(0.3)));
        assertEquals(List.of(60, false, "HIGH", 0.3f), List.of(fps.get(), music.get(), quality.get(), scale.get()));
    }
}
