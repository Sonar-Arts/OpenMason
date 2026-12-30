package com.openmason.engine.input;

import org.junit.jupiter.api.Test;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicInteger;

import static com.openmason.engine.input.InputCodes.KEY_W;
import static com.openmason.engine.input.InputCodes.KEY_Z;
import static com.openmason.engine.input.InputCodes.MOD_CONTROL;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** That the binding of {@code mip_*} hands things over right; the rules are ctest {@code input}'s. */
class InputBindingTest {

    private enum Act { FORWARD, UNDO, IDLE }

    private static final ActionMap<Act> MAP = ActionMap.empty(ActionMap.ActionSet.ofEnum(Act.class, a -> "act." + a.name().toLowerCase()))
        .withAnyKeys(Act.FORWARD, KEY_W, KEY_Z)
        .withKeys(Act.UNDO, List.of(KeyChord.exact(KEY_Z, MOD_CONTROL)))
        .withButtons(Act.UNDO, List.of(3, 1));

    @Test
    void mapsAnswerAndTravelThroughSettings() {
        assertEquals(Act.UNDO, MAP.actionForKey(KEY_Z, MOD_CONTROL));
        assertEquals(Act.FORWARD, MAP.actionForKey(KEY_Z, 0));
        assertNull(MAP.actionForKey(65, 0));
        assertEquals(Act.UNDO, MAP.actionForButton(1));
        assertEquals(List.of(KeyChord.any(KEY_W), KeyChord.any(KEY_Z)), MAP.keys(Act.FORWARD));
        assertEquals(List.of(3, 1), MAP.buttons(Act.UNDO));
        assertEquals(Map.of("act.forward", List.of("key:87", "key:90"), "act.undo", List.of("key:90+ctrl", "pad:3", "pad:1"), "act.idle", List.of()), MAP.toWire());

        ActionMap<Act> read = ActionMap.fromWire(Map.of("act.forward", List.of("key:65+exact"), "act.undo", List.of(), "act.idle", List.of("nonsense"), "act.other", List.of("pad:1")), MAP);
        assertEquals(List.of(KeyChord.exact(65, 0)), read.keys(Act.FORWARD));
        assertTrue(read.keys(Act.UNDO).isEmpty() && read.keys(Act.IDLE).isEmpty());
        assertNotEquals(MAP, read);
        assertEquals(MAP, ActionMap.fromWire(MAP.toWire(), read));
        assertEquals(MAP.hashCode(), ActionMap.fromWire(MAP.toWire(), read).hashCode());
        assertThrows(IllegalArgumentException.class, () -> ActionMap.empty(ActionMap.ActionSet.of(List.of("a", "b"), a -> "same")));
    }

    @Test
    void heldKeysAskTheMask() {
        MemorySegment held = Arena.ofAuto().allocate(349);
        AtomicInteger masked = new AtomicInteger(-1);
        KeyEdges edges = new KeyEdges(held, key -> {
            if (masked.get() == -2) throw new IllegalStateException("does not get through");
            return key == masked.get();
        });
        ActionKeys<Act> actions = new ActionKeys<>(MAP, edges);
        held.set(ValueLayout.JAVA_BYTE, KEY_W, (byte) 1);
        assertTrue(edges.isDown(KEY_W) && actions.held(Act.FORWARD) && !actions.held(Act.UNDO));
        assertTrue(actions.pressedOnce(Act.FORWARD));
        assertFalse(edges.pressedOnce(KEY_W));
        actions.reset(Act.FORWARD);
        masked.set(KEY_W);
        assertFalse(edges.isDown(KEY_W) || actions.pressedOnce(Act.FORWARD));
        masked.set(-2);
        assertTrue(edges.isDown(KEY_W));
    }

    @Test
    void mouseButtons() {
        MouseButtons mouse = new MouseButtons();
        mouse.onButton(1, InputCodes.PRESS);
        assertTrue(mouse.isDown(1) && !mouse.isDown(0) && !mouse.isDown(-1) && !mouse.isDown(8));
        mouse.clear();
        assertFalse(mouse.isDown(1));
    }
}
