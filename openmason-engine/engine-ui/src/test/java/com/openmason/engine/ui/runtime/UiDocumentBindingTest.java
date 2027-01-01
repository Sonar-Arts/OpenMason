package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.ActionSpec;
import com.openmason.engine.ui.data.DataCell;
import com.openmason.engine.ui.data.DataType;
import com.openmason.engine.ui.data.HostContract;
import com.openmason.engine.ui.data.UiHost;
import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.runtime.input.UiInputRouter;
import com.openmason.engine.ui.script.UiScriptServices;
import org.junit.jupiter.api.Test;

import java.io.ByteArrayInputStream;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertInstanceOf;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** The marshalling of mui_document_* and mui_open_document; what they do is ctest {@code ui_doc_import}. */
class UiDocumentBindingTest {

    private static final HostContract GAME = HostContract.of("t:game", 1);

    private final Map<String, String> files = new HashMap<>();
    private final UiContent content = new UiContent("ui/", List.of(), path -> {
        String file = files.get(path);
        return file == null ? null : new ByteArrayInputStream(file.getBytes(StandardCharsets.UTF_8));
    });
    private final UiHost host = new UiHost();
    private final DataCell session = host.data().register("session", new DataCell(DataType.object("name",
        DataType.string()), new UiValue.Obj(Map.of("name", UiValue.of("Ada")))), GAME);

    private static String json(String id, String text, String more) {
        return """
            {"manifest": {"documentId": "%s", "hostApis": [{"id": "t:game", "version": 1}]},
             "document": {"root": {"id": "root", "type": "Box", "style": {"width": 100, "height": 40}, "children": [
                {"id": "who", "type": "Label", "bindings": [{"target": "prop:text", "path": "%s"}]},
                {"id": "go", "type": "Button", "name": "go", "style": {"width": 50, "height": 20}}]}%s}}
            """.formatted(id, text, more);
    }

    private UiDocumentView open(UiDocument document) {
        return UiDocuments.open(document, UiDocuments.Options.of(null, Map.of()).requiring(host));
    }

    @Test
    void aDocumentRunsOnItsHost() throws IOException {
        try (UiDocument document = UiDocument.json(content, json("t:ui/a", "session.name", ""), false);
             UiDocumentView view = open(document)) {
            assertEquals("t:ui/a", document.id());
            assertEquals(List.of(), document.check(host));
            UiDocuments.bind(view, host);
            view.layout(200, 100, 1, 1);
            UiElement who = view.instance().find("who");
            assertEquals("Ada", who.text("text"));
            assertEquals(new UiRect(0, 0, 100, 40), view.instance().root().rect());
            assertEquals("go", view.instance().q("#go").id());
            session.set(new UiValue.Obj(Map.of("name", UiValue.of("Bo"))));
            view.layout(200, 100, 1, 1);
            assertEquals("Bo", who.text("text"));
            assertEquals(UiValue.of(50), view.instance().find("go").style("width"));
        }
    }

    @Test
    void whatIsRefusedSaysWhy() throws IOException {
        assertThrows(FileNotFoundException.class,
            () -> UiDocument.screen(content, "x", "ui/x.omui", "t:ui/x", content.opener()));
        files.put("ui/x.omui", "junk");
        UiFormatException junk = assertThrows(UiFormatException.class,
            () -> UiDocument.screen(content, "x", "ui/x.omui", "t:ui/x", content.opener()));
        assertFalse(junk.findings().isEmpty());

        try (UiDocument document = UiDocument.json(content, json("t:ui/a", "weather.now", ""), false)) {
            UiActivationException e = assertThrows(UiActivationException.class, () -> open(document));
            assertEquals("UNKNOWN_DATA_SOURCE", e.findings().getFirst().code());
            assertTrue(e.getMessage().contains("t:ui/a"), e.getMessage());
            assertEquals(e.findings(), document.check(host));
        }
        UiContent broken = new UiContent("ui/", List.of(), path -> {
            throw new IOException("bad disk");
        });
        IOException unread = assertThrows(IOException.class,
            () -> UiDocument.screen(broken, "x", "ui/x.omui", "t:ui/x", broken.opener()));
        assertTrue(unread.getMessage().contains("bad disk"), unread.getMessage());
    }

    @Test
    void anotherVersionTakesItsPlaceOrIsRefused() throws IOException {
        try (UiDocument first = UiDocument.json(content, json("t:ui/a", "session.name", ""), false);
             UiDocument unfit = UiDocument.json(content, json("t:ui/a", "weather.now", ""), false);
             UiDocument second = UiDocument.json(content, json("t:ui/a", "session.name", "").replace("\"go\"", "\"stop\""),
                 false);
             UiDocumentView view = open(first)) {
            UiDocuments.bind(view, host);
            view.instance().find("who").setState(UiElement.HOVER, true);
            assertThrows(UiActivationException.class, () -> view.instance().replace(unfit, host));
            view.instance().replace(second, host);
            assertTrue(view.instance().find("who").hasState(UiElement.HOVER), "elements keep their state by key");
            assertNull(view.instance().find("go"));
            assertEquals("stop", view.instance().find("stop").id());
        }
    }

    @Test
    void aDocumentMayCloseItselfFromItsOwnHandler() throws IOException {
        List<UiValue> asked = new ArrayList<>();
        UiDocumentView[] view = new UiDocumentView[1];
        host.actions().register(ActionSpec.of("t:leave", GAME, DataType.object("why", DataType.string()), null),
            (args, call) -> {
                asked.add(args);
                view[0].close();
                return null;
            });
        String lua = ", \"codeBehind\": \"main\"}, \"scripts\": {\"main\": \"local M = {}\\nfunction M.on_open() "
            + "ui.q('#go'):on('click', function() ui.action('t:leave', {why = 'done'}) end) end\\nreturn M\"";
        try (UiDocument document = UiDocument.json(content, json("t:ui/a", "session.name", lua), false)) {
            view[0] = open(document);
            UiDocuments.scripts(view[0], host, UiScriptServices.NONE, null);
            assertEquals(List.of(), view[0].scripts().diagnostics());
            view[0].layout(200, 100, 1, 1);
            view[0].pointerMove(5, 5);
            view[0].pointerDown(5, 5);
            view[0].pointerUp(5, 5);
            assertEquals(List.of(new UiValue.Obj(Map.of("why", UiValue.of("done")))), asked);
            assertTrue(view[0].instance().isClosed());
            assertInstanceOf(UiValue.Null.class, view[0].instance().call("root"), "a closed one answers nothing");
        }
    }

    /** A screen whose code-behind is {@code lua}; its button "go" and its label "who". */
    private UiDocumentView scripted(String lua, UiScriptServices services) throws IOException {
        String more = ", \"codeBehind\": \"main\"}, \"scripts\": {\"main\": \"" + lua.replace("\n", "\\n") + "\"";
        try (UiDocument document = UiDocument.json(content, json("t:ui/a", "session.name", more), false)) {
            UiDocumentView view = open(document);
            UiDocuments.scripts(view, host, services, null);
            assertEquals(List.of(), view.scripts().diagnostics());
            view.layout(200, 100, 1, 1);
            return view;
        }
    }

    private static void clickGo(UiDocumentView view) {
        view.input().pointerMove(5, 5);
        view.input().pointerDown(5, 5, UiInputRouter.PRIMARY, 0);
        view.input().pointerUp(5, 5, UiInputRouter.PRIMARY, 0);
    }

    /** An impatient host closes at once, inside the call that asked: the screen lives until that call returned. */
    @Test
    void closingFromInsideAHandlerWaitsForTheCallToReturn() throws IOException {
        UiDocumentView[] view = new UiDocumentView[1];
        List<String> heard = new ArrayList<>();
        view[0] = scripted("""
            local M = {}
            function M.on_open()
              ui.q('#go'):on('click', function() ui.close() ui.sound('t:after_close') end)
            end
            function M.on_close() ui.sound('t:on_close') end
            return M""", new UiScriptServices() {
                @Override
                public void requestClose() {
                    heard.add("close");
                    view[0].close();
                    heard.add("closed " + view[0].instance().isClosed());
                }

                @Override
                public void playSound(String id, UiValue.Obj options) {
                    heard.add(id);
                }
            });
        clickGo(view[0]);
        assertEquals(List.of("close", "closed true"), heard.subList(0, 2));
        assertTrue(heard.containsAll(List.of("t:after_close", "t:on_close")), "the handler finished, and on_close ran: " + heard);
        assertEquals(4, heard.size(), heard.toString());
        assertInstanceOf(UiValue.Null.class, view[0].instance().call("root"));
        view[0].close();
        assertEquals(4, heard.size(), "closing again does nothing");
    }

    /** The push of a value enters the document from the host's side (mud_*), its handler closes it from there. */
    @Test
    void closingWhileTheHostPushesAValueWaitsToo() throws IOException {
        UiDocumentView[] view = new UiDocumentView[1];
        List<Boolean> closed = new ArrayList<>();
        view[0] = scripted("""
            local M = {}
            function M.on_open() end
            return M""", UiScriptServices.NONE);
        view[0].instance().answer("watched", v -> {
            view[0].close();
            closed.add(view[0].instance().isClosed());
            return null;
        });
        view[0].instance().call("watch", UiValue.of("session.name"), UiValue.of(1));
        session.set(new UiValue.Obj(Map.of("name", UiValue.of("Bo"))));
        assertEquals(List.of(true), closed);
        session.set(new UiValue.Obj(Map.of("name", UiValue.of("Cy"))));
        assertEquals(1, closed.size(), "a closed document hears nothing");
        assertEquals(0, session.subscriberCount());
    }

    @Test
    void anotherVersionFromInsideAHandlerIsDeferredToo() throws IOException {
        UiDocumentView[] view = new UiDocumentView[1];
        List<String> heard = new ArrayList<>();
        String lua = """
            local M = {}
            function M.on_open()
              ui.sound('t:open')
              ui.q('#go'):on('click', function() ui.close() ui.sound('t:still_here') end)
            end
            return M""";
        String more = ", \"codeBehind\": \"main\"}, \"scripts\": {\"main\": \"" + lua.replace("\n", "\\n") + "\"";
        try (UiDocument document = UiDocument.json(content, json("t:ui/a", "session.name", more), false)) {
            view[0] = open(document);
            UiDocuments.scripts(view[0], host, new UiScriptServices() {
                @Override
                public void requestClose() {
                    view[0].instance().replace(document, host);
                }

                @Override
                public void playSound(String id, UiValue.Obj options) {
                    heard.add(id);
                }
            }, null);
            view[0].layout(200, 100, 1, 1);
            clickGo(view[0]);
            view[0].frame(0.016);
            assertFalse(view[0].instance().isClosed());
            assertEquals(List.of("t:open", "t:open", "t:still_here"), heard.stream().sorted().toList(), heard.toString());
            view[0].close();
        }
    }

    @Test
    void onCloseAskingToCloseAgainIsANoOp() throws IOException {
        UiDocumentView[] view = new UiDocumentView[1];
        int[] asked = new int[1];
        view[0] = scripted("""
            local M = {}
            function M.on_open() end
            function M.on_close() ui.close() end
            return M""", new UiScriptServices() {
                @Override
                public void requestClose() {
                    asked[0]++;
                    view[0].close();
                }
            });
        view[0].close();
        assertTrue(view[0].instance().isClosed());
        assertEquals(1, asked[0], "on_close ran once");
    }

    @Test
    void theEngineKnowsItsNames() {
        assertTrue(UiDocuments.isBuiltIn("Label"));
        assertFalse(UiDocuments.isBuiltIn("ItemSlot"));
        assertTrue(UiDocuments.isThemeName("t:slot"));
        assertFalse(UiDocuments.isThemeName("auto"));
        assertFalse(UiDocuments.isThemeName("not a name"));
    }
}
