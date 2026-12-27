package com.openmason.main.systems.mcp;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.api.ServiceRegistry;
import com.openmason.main.systems.ViewportController;
import com.openmason.main.systems.services.EditorServices;
import com.openmason.main.systems.threading.MainThreadExecutor;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** {@code viewport_debug_draw}: its shapes reach the viewport, and a bad one keeps all of them out. */
class DebugShapesTest {

    private static final ObjectMapper JSON = new ObjectMapper();

    private ViewportViewService service;

    @BeforeEach
    void setUp() {
        MainThreadExecutor.bindToCurrentThread();
        ServiceRegistry registry = new ServiceRegistry();
        registry.put(ViewportController.class, new ViewportController());
        service = new ViewportViewService(new EditorServices(registry));
    }

    private int draw(String shapes, boolean clear) throws Exception {
        return (int) service.debugDraw(DebugShapes.read(JSON.readTree(shapes)), clear).get("lines");
    }

    private void refused(String shape, String why) {
        String message = assertThrows(IllegalArgumentException.class, () -> draw("[" + shape + "]", false)).getMessage();
        assertTrue(message.startsWith("shapes[0]: ") && message.contains(why), message);
    }

    @Test
    void everyTypeDraws() throws Exception {
        assertEquals(3, draw("[{\"type\":\"path\",\"points\":[0,0,0,1,0,0,1,1,0],\"closed\":true}]", false));
        assertEquals(5, draw("[{\"type\":\"points\",\"points\":[0,0,0,1,0,0],\"color\":[255,0,0,255]}]", false));
        assertEquals(17, draw("[{\"type\":\"box\",\"min\":[0,0,0],\"max\":[1,1,1],\"seconds\":2}]", false));
        assertEquals(12, draw("[{\"type\":\"camera\",\"eye\":[0,2,0],\"target\":[0,0,0]}]", true));
        assertEquals(12 + 96 + 32, draw("[{\"type\":\"sphere\",\"center\":[0,1,0],\"radius\":0.5,\"through\":true},"
                + "{\"type\":\"circle\",\"center\":[0,1,0],\"radius\":0.5}]", false));
        assertEquals(0, draw("null", true));
    }

    @Test
    void badShapesAreNamed() throws Exception {
        refused("{\"type\":\"cube\"}", "unknown type cube");
        refused("{\"type\":\"path\",\"points\":[0,0,0]}", "at least 2");
        refused("{\"type\":\"sphere\",\"center\":[0,0,0]}", "missing radius");
        refused("{\"type\":\"box\",\"min\":[0,0,0],\"max\":[1,1,1],\"width\":0}", "width");
        refused("{\"type\":\"camera\",\"eye\":[1,0,0],\"target\":[1,0,0]}", "differ");
        assertThrows(IllegalArgumentException.class, () -> draw("[{\"type\":\"points\",\"points\":[0,0,0]},{\"type\":\"cube\"}]", false));
        assertEquals(0, draw("[]", false), "nothing of a call with a bad shape");
    }
}
