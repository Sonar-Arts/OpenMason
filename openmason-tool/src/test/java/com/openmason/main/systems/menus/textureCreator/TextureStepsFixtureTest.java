package com.openmason.main.systems.menus.textureCreator;

import com.openmason.engine.format.omt.OmtDocument;
import com.openmason.engine.modeling.uv.FaceTextureMapping.UVRegion;
import com.openmason.main.systems.menus.textureCreator.TextureCreatorController.CloseReason;
import com.openmason.main.systems.menus.textureCreator.canvas.CanvasShapeMask;
import com.openmason.main.systems.menus.textureCreator.canvas.CanvasState;
import com.openmason.main.systems.menus.textureCreator.canvas.CoverageBlender;
import com.openmason.main.systems.menus.textureCreator.canvas.PixelCanvas;
import com.openmason.main.systems.menus.textureCreator.canvas.PixelPaintOps;
import com.openmason.main.systems.menus.textureCreator.canvas.PolygonShapeMask;
import com.openmason.main.systems.menus.textureCreator.color.ColorUtils;
import com.openmason.main.systems.menus.textureCreator.commands.DrawCommand;
import com.openmason.main.systems.menus.textureCreator.commands.LayerCommand;
import com.openmason.main.systems.menus.textureCreator.coordinators.PasteCoordinator;
import com.openmason.main.systems.menus.textureCreator.coordinators.ToolCoordinator;
import com.openmason.main.systems.menus.textureCreator.filters.noise.NoiseConfig;
import com.openmason.main.systems.menus.textureCreator.filters.noise.NoiseFilter;
import com.openmason.main.systems.menus.textureCreator.filters.noise.NoiseGenerator;
import com.openmason.main.systems.menus.textureCreator.filters.noise.SimplexNoiseGenerator;
import com.openmason.main.systems.menus.textureCreator.filters.noise.ValueNoiseGenerator;
import com.openmason.main.systems.menus.textureCreator.filters.noise.WhiteNoiseGenerator;
import com.openmason.main.systems.menus.textureCreator.io.DragDropHandler;
import com.openmason.main.systems.menus.textureCreator.io.TextureImporter;
import com.openmason.main.systems.menus.textureCreator.layers.Layer;
import com.openmason.main.systems.menus.textureCreator.layers.LayerManager;
import com.openmason.main.systems.menus.textureCreator.selection.RectangularSelection;
import com.openmason.main.systems.menus.textureCreator.selection.SelectionRegion;
import com.openmason.main.systems.menus.textureCreator.tools.DrawingTool;
import com.openmason.main.systems.menus.textureCreator.tools.EraserTool;
import com.openmason.main.systems.menus.textureCreator.tools.PencilTool;
import com.openmason.main.systems.menus.textureCreator.tools.ShapeTool;
import com.openmason.main.systems.menus.textureCreator.tools.ToolSet;
import com.openmason.main.systems.menus.textureCreator.tools.move.DeletedTransformOverlay;
import com.openmason.main.systems.menus.textureCreator.tools.move.MoveToolController;
import com.openmason.main.systems.menus.textureCreator.tools.move.TransformHandle;
import com.openmason.main.systems.menus.textureCreator.tools.move.TransformationState;
import imgui.ImGui;
import imgui.ImGuiIO;
import imgui.ImVec2;
import imgui.flag.ImGuiKey;
import imgui.flag.ImGuiWindowFlags;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.awt.Rectangle;
import java.io.IOException;
import java.lang.reflect.Field;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.stream.Stream;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * What the C++ editor's Texture workspace (OpenMason #208) is held to: edits of a texture, one a line, and below each the digest of the
 * layers, the picture, the selection and the undo state afterwards ({@code *.steps}); and the answers of the pure functions beneath
 * ({@code geometry.txt}). ctest {@code editor_textures} replays {@code cenda/tests/fixtures/editor/textures}, and this test holds those
 * files to the Java classes. Record the answers with {@code -Dopenmason.textures.record=true}, never from the C++ side: the commands and
 * questions stay as they are in the files.
 *
 * <p>The mouse goes through the canvas panel's own input code in a window without a renderer, and the noise through its panel's. Both panels
 * are gone from the tool (#208): {@link DeletedTexturePanels} has their logic as it was, {@link DeletedTransformOverlay} the handles' hit test.
 */
class TextureStepsFixtureTest {

    private static final Path FILES = Path.of(System.getProperty("openmason.textures.dir", "../openmason-engine/cenda/tests/fixtures/editor/textures"));
    private static final boolean RECORD = Boolean.getBoolean("openmason.textures.record");
    private static final float ORIGIN = 1000f, SIZE = 3000f, ZOOM = 8f;

    @TempDir
    Path tmp;

    @BeforeEach
    void context() {
        assumeTrue(OmtDocument.isAvailable(), "native .omt codec unavailable");
        ImGui.createContext();
        ImGuiIO io = ImGui.getIO();
        io.setIniFilename(null);
        io.setDisplaySize(SIZE, SIZE);
        io.setDeltaTime(1f / 60f);
        io.setConfigInputTrickleEventQueue(false);
        io.setConfigMacOSXBehaviors(false);
        io.getFonts().addFontDefault();
        io.getFonts().build();
    }

    @AfterEach
    void destroy() {
        ImGui.destroyContext();
    }

    @Test
    void theTexturesAreWhatThisEditorMakes() throws Exception {
        List<Path> scripts;
        try (Stream<Path> files = Files.list(FILES)) {
            scripts = files.filter(f -> f.toString().endsWith(".steps")).sorted().toList();
        }
        assertFalse(scripts.isEmpty());
        for (Path script : scripts) {
            Editor editor = new Editor();
            answer(script, "= ", line -> {
                editor.step(line);
                return editor.digest();
            });
        }
    }

    @Test
    void theGeometryIsWhatThisEditorAnswers() throws Exception {
        Path file = FILES.resolve("geometry.txt");
        List<String> told = new ArrayList<>();
        for (String line : Files.readAllLines(file)) {
            if (line.isBlank() || line.startsWith("#")) {
                told.add(line);
                continue;
            }
            int end = line.lastIndexOf(" =");
            String question = end < 0 ? line : line.substring(0, end);
            String now = question + " = " + ask(question);
            if (!RECORD) assertEquals(line, now);
            told.add(now);
        }
        if (RECORD) Files.writeString(file, String.join("\n", told) + "\n");
    }

    @FunctionalInterface
    private interface Answer {
        String to(String line) throws Exception;
    }

    private static void answer(Path file, String mark, Answer answer) throws Exception {
        List<String> told = new ArrayList<>(), lines = Files.readAllLines(file);
        for (int i = 0; i < lines.size(); i++) {
            String line = lines.get(i);
            if (line.startsWith(mark)) continue; // what an earlier run told
            told.add(line);
            if (line.isBlank() || line.startsWith("#")) continue;
            String where = file.getFileName() + ":" + (i + 1) + ": " + line;
            String now;
            try {
                now = mark + answer.to(line);
            } catch (Exception | AssertionError e) {
                throw new AssertionError(where, e);
            }
            if (!RECORD) assertEquals(i + 1 < lines.size() ? lines.get(i + 1) : "", now, where);
            told.add(now);
        }
        if (RECORD) Files.writeString(file, String.join("\n", told) + "\n");
    }

    // ── The editor, wired as TextureSession wires it ─────────────────────

    private final class Editor {
        final DeletedTexturePanels.Colour colour = new DeletedTexturePanels.Colour();
        CanvasState view = new CanvasState(); // a document has its own; this one is not framed on a face, so that points stay points
        final DeletedTexturePanels.Canvas panel = new DeletedTexturePanels.Canvas();
        final DragDropHandler drops = new DragDropHandler();
        final TextureCreatorState state = new TextureCreatorState();
        final TextureCreatorController controller = new TextureCreatorController(state);
        final ToolSet toolbar = new ToolSet();
        final ToolCoordinator tools = new ToolCoordinator(state, toolbar);
        boolean fill = true, skip = true; // the defaults of PreferencesManager, which would read and write the user's file
        final TextureCreatorPreferences preferences = new TextureCreatorPreferences(null) {
            @Override
            public boolean isShapeToolFillMode() {
                return fill;
            }

            @Override
            public boolean isSkipTransparentPixelsOnPaste() {
                return skip;
            }

            @Override
            public float getRotationSpeed() {
                return 0.5f;
            }
        };
        final PasteCoordinator pastes = new PasteCoordinator(state, controller, tools, preferences);
        int faces;

        // The mouse while a stroke is held
        boolean held, realRelease;
        int button;
        String mods = "-";
        float mouseX = ORIGIN, mouseY = ORIGIN;

        Editor() throws Exception {
            tools.setDependencies(controller, pastes);
            toolbar.setSelectionManager(state.getSelectionManager());
            toolbar.setPreferences(preferences);
            state.setCurrentTool(toolbar.getCurrentTool());
            for (DrawingTool t : toolbar.getTools()) {
                if (t instanceof PencilTool p) p.setSymmetryState(state.getSymmetryState());
                else if (t instanceof EraserTool e) e.setSymmetryState(state.getSymmetryState());
            }
            controller.setBeforeDocumentSwitch(tools::settlePendingTransform);
            controller.addDocumentListener(new TextureCreatorController.DocumentListener() {
                @Override
                public void activated(TextureDocument document) {
                    toolbar.setSelectionManager(document.getSelectionManager());
                }
            });
            panel.onDrawCallback = controller::notifyLayerModified;
            panel.onColorPickedCallback = colour::setColor;
            panel.onSelectionCreatedCallback = state::setCurrentSelection;
            frame(() -> { }); // the window is known to the mouse from its second frame on
        }

        void step(String line) throws Exception {
            boolean stay = line.startsWith("~");
            String[] s = (stay ? line.substring(1) : line).split(" ");
            assertTrue(!held || s[0].equals("up") || s[0].equals("cancel"), "a stroke is held");
            sync();
            switch (s[0]) {
                case "new" -> alone(() -> controller.newTexture(new TextureCreatorState.CanvasSize(i(s[1]), i(s[2]))) != null);
                case "open" -> alone(() -> controller.loadProject(file(s[1])));
                case "importpng" -> alone(() -> controller.importTexture(file(s[1]), new TextureCreatorState.CanvasSize(i(s[2]), i(s[3]))));
                case "face" -> alone(() -> face(s));
                case "color" -> colour.setColor(packed(s[1]));
                case "tool" -> {
                    String name = line.substring(5);
                    toolbar.setCurrentTool(toolbar.getTools().stream().filter(t -> t.getName().equals(name)).findFirst().orElseThrow());
                    state.setCurrentTool(toolbar.getCurrentTool());
                }
                case "brush" -> state.getCurrentTool().setBrushSize(i(s[1]));
                case "shape" -> toolbar.getTools().stream().filter(ShapeTool.class::isInstance).map(ShapeTool.class::cast).findFirst().orElseThrow()
                        .setCurrentShape(Arrays.stream(ShapeTool.ShapeType.values()).filter(t -> t.getDisplayName().equals(s[1])).findFirst().orElseThrow());
                case "option" -> {
                    if (s[1].equals("fill")) fill = s[2].equals("1");
                    else if (s[1].equals("skip")) skip = s[2].equals("1");
                    else throw new IllegalArgumentException(line);
                }
                case "symmetry" -> {
                    state.getSymmetryState().setMode(SymmetryState.SymmetryMode.valueOf(s[1]));
                    state.getSymmetryState().setAxisOffsetX(i(s[2]));
                    state.getSymmetryState().setAxisOffsetY(i(s[3]));
                }
                case "symtool" -> state.getSymmetryState().setEnabledForTool(s[1], s[2].equals("1"));
                case "stroke" -> drag(i(s[1]), s[2], TransformHandle.NONE, List.of(s).subList(3, s.length), stay);
                case "handle" -> drag(0, s[2], TransformHandle.valueOf(s[1]), List.of(s).subList(3, s.length), stay);
                case "rotate", "rotateframe" -> rotate(s, stay);
                case "up" -> up();
                case "confirm" -> tools.handleEnterKey();
                case "cancel" -> tools.handleEscapeKey();
                case "deselect" -> tools.deselectAll();
                case "settle" -> tools.settlePendingTransform();
                case "copy" -> {
                    if (state.hasSelection()) controller.copySelection();
                }
                case "cut" -> {
                    if (state.hasSelection()) controller.cutSelection();
                }
                case "paste" -> {
                    if (pastes.canPaste()) pastes.initiatePaste();
                }
                case "delete" -> controller.deleteSelection();
                case "undo" -> controller.undo();
                case "redo" -> controller.redo();
                case "layer" -> layer(s, line);
                case "noise" -> noise(s);
                case "facepng" -> assertTrue(controller.importTextureToFaceRegion(file(s[1])));
                case "droppng" -> dropPngs(Arrays.stream(s).skip(1).map(this::file).toArray(String[]::new));
                case "omtflat", "omtlayers" -> {
                    try { // as the dialog did: a file that does not fit changes nothing
                        if (s[0].equals("omtflat")) drops.importOMTFlattened(file(s[1]), controller.getLayerManager());
                        else drops.importOMTAllLayers(file(s[1]), controller.getLayerManager());
                        controller.notifyLayerModified();
                    } catch (Exception e) {
                        assertTrue(e.getMessage().contains("match canvas size"), e.toString());
                    }
                }
                case "op" -> op(s);
                case "save" -> {
                    Path made = made(s[1]);
                    assertTrue(controller.saveProject(made.toString()));
                    if (!RECORD && System.lineSeparator().equals("\n")) assertArrayEquals( // a manifest written on Windows has its line ends
                            Files.readAllBytes(FILES.resolve(s[1])), Files.readAllBytes(made), s[1]);
                }
                case "png" -> {
                    Path made = made(s[1]);
                    assertTrue(controller.exportTexture(made.toString()));
                    if (!RECORD) {
                        PixelCanvas then = new TextureImporter().importFromPNG(file(s[1])), now = new TextureImporter().importFromPNG(made.toString());
                        assertEquals(then.getWidth(), now.getWidth());
                        assertArrayEquals(then.getPixels(), now.getPixels(), s[1]);
                    }
                }
                default -> throw new IllegalArgumentException(line);
            }
        }

        // ── Mouse ────────────────────────────────────────────────────────

        /** What every frame of the canvas panel did first. */
        void sync() {
            PixelCanvas canvas = controller.getActiveLayerCanvas();
            if (canvas != null) canvas.setSelectionManager(state.getSelectionManager());
        }

        void frame(Runnable beforeInput) throws Exception {
            ImGuiIO io = ImGui.getIO();
            io.addMousePosEvent(mouseX, mouseY);
            io.addMouseButtonEvent(0, held && button == 0);
            io.addMouseButtonEvent(1, held && button == 1);
            io.addKeyEvent(ImGuiKey.ImGuiMod_Shift, mods.contains("s"));
            io.addKeyEvent(ImGuiKey.ImGuiMod_Ctrl, mods.contains("c"));
            io.addKeyEvent(ImGuiKey.ImGuiMod_Alt, mods.contains("a"));
            ImGui.newFrame();
            ImGui.setNextWindowPos(0, 0);
            ImGui.setNextWindowSize(SIZE, SIZE);
            ImGui.begin("canvas", ImGuiWindowFlags.NoDecoration | ImGuiWindowFlags.NoMove | ImGuiWindowFlags.NoSavedSettings);
            assertTrue(!controller.hasOpenDocument() || ImGui.isWindowHovered());
            sync();
            beforeInput.run();
            panel.handleInput(controller.getActiveLayerCanvas(), view, state.getCurrentTool(), colour.getCurrentColor(),
                    new ImVec2(ORIGIN, ORIGIN), controller.getCommandHistory());
            ImGui.end();
            ImGui.endFrame();
        }

        void at(String point) {
            String[] p = point.split(",");
            mouseX = ORIGIN + (i(p[0]) + 0.5f) * ZOOM;
            mouseY = ORIGIN + (i(p[1]) + 0.5f) * ZOOM;
        }

        void drag(int button, String mods, TransformHandle handle, List<String> points, boolean stay) throws Exception {
            this.button = button;
            this.mods = mods;
            held = true;
            realRelease = false;
            for (int n = 0; n < points.size(); n++) {
                at(points.get(n));
                frame(n == 0 ? () -> set(toolbar.getMoveToolInstance(), "hoveredHandle", handle) : () -> { });
            }
            if (!stay) up();
        }

        /** The panel's frame tells the move tool the mouse's way before it looks at the buttons; {@code rotateframe} does so at the release too. */
        void rotate(String[] s, boolean stay) throws Exception {
            MoveToolController move = toolbar.getMoveToolInstance();
            drag(0, s[1], TransformHandle.ROTATE, List.of("0,0"), true);
            Object dragged = get(move, "dragContext");
            if (state.getCurrentTool() == move && dragged != null && (boolean) get(dragged, "rotation")) {
                set(move, "isMouseCaptured", true); // there is no window to take the mouse
            }
            for (int n = 2; n < s.length; n++) {
                float way = Float.parseFloat(s[n]);
                frame(() -> move.updateMouseDelta(way));
            }
            realRelease = s[0].equals("rotateframe");
            if (!stay) up();
        }

        void up() throws Exception {
            assertTrue(held);
            held = false;
            frame(realRelease ? () -> toolbar.getMoveToolInstance().updateMouseDelta(0) : () -> { });
        }

        // ── Documents, layers, files ─────────────────────────────────────

        /** Opens a document and closes the others; when it does not open, all stays. */
        void alone(java.util.concurrent.Callable<Boolean> open) throws Exception {
            List<TextureDocument> before = controller.getDocuments();
            before.forEach(controller::detachFromFile); // a file that is open would only be shown
            if (open.call()) {
                controller.closeDocuments(before, CloseReason.USER);
                view = new CanvasState();
            }
            sync();
        }

        boolean face(String[] s) {
            int w = i(s[1]), h = i(s[2]), n = i(s[7]);
            UVRegion uv = new UVRegion(f(s[3]), f(s[4]), f(s[5]), f(s[6]));
            controller.prepareBlankCanvas(w, h, packed("CCCCCCFF"));
            CanvasShapeMask mask = n == 0 ? null
                    : PolygonShapeMask.fromUVRegion(w, h, uv.u0(), uv.v0(), uv.u1(), uv.v1(), every(s, 8, n), every(s, 9, n));
            int face = faces++;
            return controller.openFaceRegion(face, face + 1, uv, mask, 800, 600) != null;
        }

        void layer(String[] s, String line) {
            LayerManager layers = controller.getLayerManager();
            int n = s[1].equals("add") ? -1 : i(s[2]);
            switch (s[1]) {
                case "add" -> controller.getCommandHistory().executeCommand(LayerCommand.addLayer(layers, line.substring("layer add ".length())));
                case "duplicate" -> controller.getCommandHistory().executeCommand(LayerCommand.duplicateLayer(layers, n));
                case "remove" -> controller.getCommandHistory().executeCommand(LayerCommand.removeLayer(layers, n));
                case "move" -> controller.getCommandHistory().executeCommand(LayerCommand.moveLayer(layers, n, i(s[3])));
                case "merge" -> layers.mergeLayerDown(n);
                case "visible" -> layers.setLayerVisibility(n, s[3].equals("1"));
                case "opacity" -> layers.setLayerOpacity(n, f(s[3]));
                case "name" -> layers.renameLayer(n, line.substring("layer name  ".length() + s[2].length()));
                case "active" -> layers.setActiveLayer(n);
                default -> throw new IllegalArgumentException(line);
            }
        }

        void noise(String[] s) throws Exception {
            DeletedTexturePanels.Noise noise = new DeletedTexturePanels.Noise(controller::getLayerManager, controller::getCommandHistory);
            int algorithm = List.of("Simplex", "Value", "White").indexOf(s[1]);
            long seed = Long.parseLong(s[9]);
            noise.selectedAlgorithm = algorithm;
            noise.strength = f(s[2]);
            noise.gradient = s[3].equals("1");
            noise.blur = f(s[5]);
            noise.octaves = i(s[6]);
            noise.spread = f(s[7]);
            noise.edgeSoftness = f(s[8]);
            noise.noiseSeed = seed;
            noise.activeSelection = state.getCurrentSelection();
            noise.startPreview();
            if (f(s[4]) != 1f) { // the panel has no control for the scale: the preview again, with another one
                PixelCanvas canvas = controller.getActiveLayerCanvas();
                noise.originalPixels.forEach((at, was) -> canvas.setPixel(at % canvas.getWidth(), at / canvas.getWidth(), was));
                NoiseGenerator made = algorithm == 0 ? new SimplexNoiseGenerator(seed) : algorithm == 1 ? new ValueNoiseGenerator(seed) : new WhiteNoiseGenerator(seed);
                new NoiseFilter(new NoiseConfig(made, f(s[2]), s[3].equals("1"), f(s[4]), f(s[5]), i(s[6]), f(s[7]), f(s[8])))
                        .apply(canvas, state.getCurrentSelection());
            }
            noise.acceptNoise();
        }

        /** What a drop of files on the deleted editor did (TextureCreatorImGui.processDroppedFiles). */
        void dropPngs(String[] files) {
            if (drops.processDroppedPNGFiles(files, controller.getLayerManager()) == 0) return;
            controller.notifyLayerModified();
            Rectangle b = drops.getLastImportedBounds();
            if (b == null) return;
            RectangularSelection selection = new RectangularSelection(b.x, b.y, b.x + b.width - 1, b.y + b.height - 1);
            state.setCurrentSelection(selection);
            tools.switchToMoveTool();
            tools.getMoveTool().setupMoveSession(controller.getActiveLayerCanvas(), selection);
        }

        void op(String[] s) {
            PixelCanvas canvas = controller.getActiveLayerCanvas();
            PixelPaintOps.PixelWriter write = (x, y, c) -> {
                int was = canvas.getPixel(x, y);
                canvas.setPixel(x, y, c);
                return canvas.getPixel(x, y) != was ? 1 : 0;
            };
            switch (s[1]) {
                case "ellipse" -> PixelPaintOps.ellipse(write, i(s[2]), i(s[3]), i(s[4]), i(s[5]), packed(s[6]), s[7].equals("1"));
                case "rect" -> PixelPaintOps.rect(write, i(s[2]), i(s[3]), i(s[4]), i(s[5]), packed(s[6]), s[7].equals("1"));
                case "line" -> PixelPaintOps.line(write, i(s[2]), i(s[3]), i(s[4]), i(s[5]), packed(s[6]));
                case "flood" -> PixelPaintOps.flood(canvas, write, canvas::isEditablePixel, i(s[2]), i(s[3]), packed(s[4]));
                case "outline" -> PixelPaintOps.outline(write, canvas.getPixels().clone(), canvas.getWidth(), canvas.getHeight(), s[2].equals("1"),
                        s[3].equals("-") ? null : packed(s[3]));
                default -> throw new IllegalArgumentException(s[1]);
            }
        }

        String file(String name) {
            return FILES.resolve(name).toAbsolutePath().normalize().toString();
        }

        Path made(String name) {
            return RECORD ? FILES.resolve(name).toAbsolutePath().normalize() : tmp.resolve(name);
        }

        // ── Digest ───────────────────────────────────────────────────────

        String digest() {
            Fnv d = new Fnv();
            LayerManager layers = controller.getLayerManager();
            d.i32(layers.getCanvasWidth()).i32(layers.getCanvasHeight()).i32(layers.getLayerCount()).i32(layers.getActiveLayerIndex());
            for (Layer l : layers.getLayers()) {
                for (byte b : l.getName().getBytes(StandardCharsets.UTF_8)) d.u8(b);
                d.u8(0).u8(l.isVisible() ? 1 : 0).i32(Float.floatToIntBits(l.getOpacity()));
                for (int p : l.getCanvas().getPixels()) d.i32(p);
            }
            for (int p : picture().getPixels()) d.i32(p);
            SelectionRegion sel = state.getCurrentSelection();
            if (sel == null || sel.isEmpty()) {
                d.u8(0);
            } else {
                Rectangle b = sel.getBounds();
                d.u8(1).u8(sel.getType() == SelectionRegion.SelectionType.RECTANGLE ? 0 : 1).i32(b.x).i32(b.y).i32(b.width).i32(b.height);
                for (int y = b.y; y < b.y + b.height; y++) for (int x = b.x; x < b.x + b.width; x++) d.u8(sel.contains(x, y) ? 1 : 0);
            }
            return d.u8(controller.getCommandHistory().canUndo() ? 1 : 0).u8(controller.getCommandHistory().canRedo() ? 1 : 0).toString();
        }

        /** The composite; while the mouse is held, what the canvas shows. */
        private PixelCanvas picture() {
            controller.getLayerManager().markCompositeDirty();
            if (held && state.getCurrentTool() instanceof MoveToolController move && move.hasPreviewLayer()) {
                return move.getPreviewLayer().createMultiLayerPreviewCanvas(controller.getBackgroundCanvas(), controller.getActiveLayerCanvas());
            }
            return controller.getCompositedCanvas();
        }
    }

    // ── Geometry ─────────────────────────────────────────────────────────

    private static String ask(String question) throws Exception {
        String[] s = question.split(" ");
        return switch (s[0]) {
            case "detect" -> {
                CanvasState view = view(s[12], s[13], s[14]);
                yield DeletedTransformOverlay.detectHandle(f(s[1]), f(s[2]), new Rectangle(i(s[3]), i(s[4]), i(s[5]), i(s[6])),
                        new TransformationState(d(s[7]), d(s[8]), d(s[9]), d(s[10]), d(s[11])), view, f(s[15]), f(s[16])).toString();
            }
            case "view" -> switch (s[1]) {
                case "zoom" -> "" + view(s[2], "0", "0").getZoomLevel();
                case "in", "out" -> {
                    CanvasState view = view(s[2], "0", "0");
                    if (s[1].equals("in")) view.zoomIn(f(s[3]));
                    else view.zoomOut(f(s[3]));
                    yield "" + view.getZoomLevel();
                }
                case "reset" -> {
                    CanvasState view = view(s[2], s[3], s[4]);
                    view.resetView();
                    yield told(view);
                }
                case "fit" -> "" + CanvasState.calculateZoomToFit(i(s[2]), i(s[3]), f(s[4]), f(s[5]));
                case "frame" -> {
                    CanvasState view = view(s[2], s[3], s[4]);
                    view.frameTo(f(s[5]), f(s[6]), f(s[7]), f(s[8]), i(s[9]), i(s[10]), f(s[11]), f(s[12]));
                    yield told(view);
                }
                case "coords" -> {
                    int[] at = new int[2];
                    view(s[2], s[3], s[4]).screenToCanvasCoords(f(s[5]), f(s[6]), f(s[7]), f(s[8]), at);
                    yield at[0] + " " + at[1];
                }
                default -> throw new IllegalArgumentException(question);
            };
            case "polygon" -> mask(new PolygonShapeMask(i(s[1]), i(s[2]), every(s, 4, i(s[3])), every(s, 5, i(s[3]))));
            case "uvpolygon" -> mask(PolygonShapeMask.fromUVRegion(i(s[1]), i(s[2]), f(s[3]), f(s[4]), f(s[5]), f(s[6]), every(s, 8, i(s[7])), every(s, 9, i(s[7]))));
            case "hsv" -> ColorUtils.toHexString(ColorUtils.hsvToPackedColor(f(s[1]), f(s[2]), f(s[3]), i(s[4])));
            case "rgb" -> {
                float[] hsv = ColorUtils.rgbToHsv(i(s[1]), i(s[2]), i(s[3]));
                yield hsv[0] + " " + hsv[1] + " " + hsv[2];
            }
            case "hex" -> ColorUtils.toHexString(ColorUtils.fromHexString(question.substring(question.indexOf('"') + 1, question.lastIndexOf('"'))));
            case "blend" -> ColorUtils.toHexString(PixelCanvas.blendColors(packed(s[1]), packed(s[2])));
            case "coverage" -> ColorUtils.toHexString(CoverageBlender.blendWithCoverage(packed(s[1]), packed(s[2]), f(s[3])));
            default -> throw new IllegalArgumentException(question);
        };
    }

    private static CanvasState view(String zoom, String panX, String panY) {
        CanvasState view = new CanvasState();
        view.setZoomLevel(f(zoom));
        view.adjustPanOffset(f(panX), f(panY));
        return view;
    }

    private static String told(CanvasState view) {
        return view.getZoomLevel() + " " + view.getPanOffsetX() + " " + view.getPanOffsetY();
    }

    /** Which pixels are inside, a byte each, then how far, float bits each; both row by row. */
    private static String mask(PolygonShapeMask mask) {
        Fnv d = new Fnv();
        for (int y = 0; y < mask.getHeight(); y++) for (int x = 0; x < mask.getWidth(); x++) d.u8(mask.isEditable(x, y) ? 1 : 0);
        for (int y = 0; y < mask.getHeight(); y++) for (int x = 0; x < mask.getWidth(); x++) d.i32(Float.floatToIntBits(mask.getCoverage(x, y)));
        return d.toString();
    }

    /** FNV-1a 64; integers little endian. */
    private static final class Fnv {
        private long hash = 0xcbf29ce484222325L;

        Fnv u8(int b) {
            hash = (hash ^ (b & 0xFF)) * 0x100000001b3L;
            return this;
        }

        Fnv i32(int v) {
            return u8(v).u8(v >> 8).u8(v >> 16).u8(v >> 24);
        }

        @Override
        public String toString() {
            return String.format("%016x", hash);
        }
    }

    // ── Small things ─────────────────────────────────────────────────────

    /** Every second word from {@code from} on: the x or the y of the points. */
    private static float[] every(String[] s, int from, int n) {
        float[] out = new float[n];
        for (int k = 0; k < n; k++) out[k] = f(s[from + 2 * k]);
        return out;
    }

    private static int packed(String rrggbbaa) {
        return Integer.reverseBytes(Integer.parseUnsignedInt(rrggbbaa, 16));
    }

    private static int i(String s) {
        return Integer.parseInt(s);
    }

    private static float f(String s) {
        return Float.parseFloat(s);
    }

    private static double d(String s) {
        return Double.parseDouble(s);
    }

    private static Field field(Class<?> type, String name) {
        try {
            Field f = type.getDeclaredField(name);
            f.setAccessible(true);
            return f;
        } catch (ReflectiveOperationException e) {
            throw new AssertionError(e);
        }
    }

    private static void set(Object of, String name, Object value) {
        try {
            field(of.getClass(), name).set(of, value);
        } catch (IllegalAccessException e) {
            throw new AssertionError(e);
        }
    }

    private static Object get(Object of, String name) throws IllegalAccessException {
        return field(of.getClass(), name).get(of);
    }
}
