package com.openmason.engine.ui.script;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.ui.masonry.MKeys;
import com.openmason.engine.ui.runtime.input.InputDevice;
import org.junit.jupiter.api.Test;

import java.util.List;

import static com.openmason.engine.ui.runtime.UiDocs.box;
import static com.openmason.engine.ui.runtime.UiDocs.node;
import static com.openmason.engine.ui.runtime.UiDocs.screen;
import static org.junit.jupiter.api.Assertions.assertEquals;

/**
 * A focused control clicked from the keyboard or a controller has no pointer position. Its NaN coordinates used to make
 * the event unencodable for Lua, so a scripted button never heard keyboard activation (#299: found on the pause and
 * main menus). They are now simply absent.
 */
class ScriptKeyboardClickTest {

    @Test
    void scriptsHearClicksWithAndWithoutAPosition() {
        OmuiArchive doc = ScriptRig.withCode(screen("t:ui/click", box("root").style("align-items", "flex-start").kids(
            node("ok", "Button").name("ok").style("width", 40).style("height", 60))), """
            function on_open(ui)
              ui.q("#ok"):on("click", function(e)
                ui.log(e.device .. " " .. tostring(e.x) .. " " .. tostring(e.y) .. " " .. tostring(e.lx))
              end)
            end
            """);
        try (ScriptRig rig = new ScriptRig(doc)) {
            rig.view.input().focus().focus(rig.el("ok"), InputDevice.KEYBOARD);
            rig.view.input().keyDown(MKeys.KEY_ENTER, 0, false);
            rig.view.input().keyUp(MKeys.KEY_ENTER, 0);
            rig.click("ok");
            assertEquals(List.of("keyboard nil nil nil", "mouse 20 30 20"), rig.log());
        }
    }
}
