package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.ui.masonry.MKeys;
import org.junit.jupiter.api.Test;

import java.util.List;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNull;

/** Bindings, remapping, settings round trip and the hints that follow them (#288). */
class UiActionMapTest {

    @Test
    void defaultsAndModifierMatching() {
        UiActionMap m = UiActionMap.defaults();
        assertEquals(UiAction.NEXT, m.actionForKey(MKeys.KEY_TAB, 0));
        assertEquals(UiAction.PREVIOUS, m.actionForKey(MKeys.KEY_TAB, MKeys.MOD_SHIFT));
        assertNull(m.actionForKey(MKeys.KEY_TAB, MKeys.MOD_CONTROL), "Ctrl+Tab is not bound");
        assertEquals(UiAction.NAVIGATE_UP, m.actionForKey(MKeys.KEY_UP, MKeys.MOD_SHIFT), "arrows match any modifier");
        assertEquals(UiAction.NEXT, m.actionForKey(MKeys.KEY_TAB, 0x10), "Caps Lock is not a modifier");
        assertEquals(UiAction.SUBMIT, m.actionForKey(MKeys.KEY_SPACE, 0));
        assertNull(m.actionForKey(MKeys.KEY_SPACE, MKeys.MOD_SHIFT));
    }

    @Test
    void wireRoundTripKeepsRemapsAndFillsNewActions() {
        Map<String, List<String>> wire = new java.util.HashMap<>(UiActionMap.defaults().toWire());
        assertEquals(List.of("pad:0"), wire.get("ui.submit").stream().filter(b -> b.startsWith("pad:")).toList());
        wire.put("ui.submit", List.of("key:69+exact", "pad:0"));
        wire.put("ui.cancel", List.of("key:256", "pad:3"));
        UiActionMap remapped = UiActionMap.fromWire(wire);
        assertEquals(UiAction.SUBMIT, remapped.actionForKey(69, 0));
        assertNull(remapped.actionForKey(MKeys.KEY_SPACE, 0));
        assertEquals(List.of("key:69+exact", "pad:0"), remapped.toWire().get("ui.submit"));
        assertEquals(List.of("key:256", "pad:3"), remapped.toWire().get("ui.cancel"));
        assertEquals(remapped, UiActionMap.fromWire(remapped.toWire()));
        Map<String, List<String>> old = Map.of("ui.submit", List.of("key:69+exact", "garbage", "pad:x"),
            "ui.unknown", List.of("key:1"));
        UiActionMap read = UiActionMap.fromWire(old);
        assertEquals(UiAction.SUBMIT, read.actionForKey(69, 0));
        assertEquals(UiActionMap.defaults().toWire().get("ui.cancel"), read.toWire().get("ui.cancel"),
            "actions missing from an older file keep their defaults");
    }

    @Test
    void bindingTyposNeverUnbindOrInventChords() {
        UiActionMap m = UiActionMap.fromWire(Map.of(
            "ui.submit", List.of("key:69+shitf"),
            "ui.cancel", List.of("garbage", "key:x")));
        assertEquals(UiActionMap.defaults().toWire().get("ui.submit"), m.toWire().get("ui.submit"),
            "an unreadable entry keeps the default");
        assertNull(m.actionForKey(69, 0));
        assertEquals(UiAction.CANCEL, m.actionForKey(MKeys.KEY_ESCAPE, 0), "cancel stays reachable");
    }
}
