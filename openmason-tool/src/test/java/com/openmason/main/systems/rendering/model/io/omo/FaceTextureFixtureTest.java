package com.openmason.main.systems.rendering.model.io.omo;

import com.openmason.engine.modeling.EditableModel;
import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.extraction.FaceExtractor;
import com.openmason.engine.modeling.uv.FaceProjectionUtil;
import com.openmason.engine.modeling.uv.FaceTextureSizer;
import com.openmason.engine.modeling.uv.MaterialDefinition;
import com.openmason.main.systems.menus.textureCreator.FaceEditorBridge;
import com.openmason.main.systems.menus.textureCreator.TextureCreatorController;
import com.openmason.main.systems.menus.textureCreator.TextureCreatorState;
import com.openmason.main.systems.menus.textureCreator.canvas.PixelCanvas;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * What "Edit Texture" gives each face of a few models: the size of its texture, its outline there, and the pixels somebody starts to
 * paint on when its picture is stretched to that size. The C++ editor is held to the same lines (OpenMason #208, ctest
 * {@code editor_meshes}). Record with {@code -Dopenmason.meshes.record=true}, never from the C++ side.
 */
class FaceTextureFixtureTest {

    private static final Path FILES = Path.of("../openmason-engine/cenda/tests/fixtures/editor/meshes");
    private static final List<String> MODELS = List.of("shapes-32.omo", "topology-37.omo", "textures-16.omo");
    private static final int WIDTH = 12, HEIGHT = 20;

    @Test
    void facesAreOpenedAsThisEditorOpensThem() throws IOException {
        assumeTrue(NativeModel.isAvailable(), "native model editing unavailable");
        List<String> lines = new ArrayList<>();
        for (String model : MODELS) {
            lines.add("model " + model);
            faces(HeadlessOmo.open(FILES.resolve(model)).model(), lines);
        }
        assertTrue(lines.size() > 100);
        Path file = FILES.resolve("face-textures.txt");
        if (Boolean.getBoolean("openmason.meshes.record")) Files.write(file, lines);
        assertEquals(Files.readAllLines(file), lines);
    }

    private static void faces(EditableModel model, List<String> lines) {
        int material = 1000;
        model.getFaceTextureManager().registerMaterial(new MaterialDefinition(material, "Picture", 1,
                MaterialDefinition.RenderLayer.OPAQUE, MaterialDefinition.MaterialProperties.NONE));
        FaceExtractor.FaceExtractionResult faces = model.extractFaceData();
        for (int face = 0; face < faces.faceCount(); face++) {
            if (faces.verticesPerFace()[face] < 3) continue;
            var size = FaceTextureSizer.computeForFace(faces, face, FaceTextureSizer.DEFAULT_PIXELS_PER_UNIT);
            float[] corners = new float[faces.verticesPerFace()[face] * 3];
            System.arraycopy(faces.positions(), faces.faceOffsets()[face], corners, 0, corners.length);
            float[][] flat = FaceProjectionUtil.projectFaceToLocalSpace(corners, corners.length / 3);

            model.setFaceMaterial(face, material);
            float[][] outline = model.extractFacePolygonFromUVs(face);
            PixelCanvas picture = picture();
            if (size != null) picture = picture.resized(size.width(), size.height());
            lines.add(face + " " + picture.getWidth() + "x" + picture.getHeight() + " " + digest(flat) + " " + digest(outline)
                    + " " + digest(opened(model, face, outline, picture)));
        }
    }

    private static int[] opened(EditableModel model, int face, float[][] outline, PixelCanvas picture) {
        TextureCreatorController controller = new TextureCreatorController(new TextureCreatorState());
        FaceEditorBridge bridge = new FaceEditorBridge(controller);
        bridge.prepareCanvasFromPixels(picture.getWidth(), picture.getHeight(), picture.getPixelsAsRGBABytes());
        assertTrue(outline != null
                ? bridge.openFaceForEditing(model.getFaceTextureManager(), face, outline[0], outline[1], 800, 600)
                : bridge.openRectFaceForEditing(model.getFaceTextureManager(), face, 800, 600));
        return controller.getLayerManager().compositeLayersToCanvas().getPixels();
    }

    private static PixelCanvas picture() {
        PixelCanvas out = new PixelCanvas(WIDTH, HEIGHT);
        for (int i = 0; i < WIDTH * HEIGHT; i++) out.getPixels()[i] = 0xFF000000 | i * 0x010307;
        return out;
    }

    private static String digest(float[][] polygon) {
        if (polygon == null) return "none";
        int[] bits = new int[polygon[0].length * 2];
        for (int i = 0; i < polygon[0].length; i++) {
            bits[i] = Float.floatToRawIntBits(polygon[0][i]);
            bits[polygon[0].length + i] = Float.floatToRawIntBits(polygon[1][i]);
        }
        return digest(bits);
    }

    /** FNV-1a over the numbers' bytes, the lowest first. */
    private static String digest(int[] numbers) {
        long h = 0xcbf29ce484222325L;
        for (int n : numbers) {
            for (int shift = 0; shift < 32; shift += 8) h = (h ^ (n >>> shift & 0xFF)) * 0x100000001b3L;
        }
        return String.format("%016x", h);
    }
}
