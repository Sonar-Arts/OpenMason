package com.openmason.main.shell;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.entity.model.EntityAsset;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.entity.model.EntityModelLoader;
import com.openmason.engine.entity.model.EntityModelSource;
import com.openmason.engine.entity.model.EntityPart;
import com.openmason.engine.format.omt.OmtCompositor;
import com.openmason.engine.modeling.EditableModel;
import com.openmason.engine.rendering.gl.TextureUploader;
import com.openmason.engine.rendering.model.draw.ClipLayers;
import com.openmason.engine.rendering.model.draw.MaterialTextures;
import com.openmason.engine.rendering.model.draw.ModelAppearance;
import com.openmason.engine.rendering.model.draw.ModelLighting;
import com.openmason.engine.rendering.model.draw.ModelPoseSolver;
import com.openmason.engine.rendering.model.draw.UploadedModel;
import com.openmason.engine.rendering.shaders.ShaderManager;
import com.openmason.engine.rendering.viewer.ModelViewer;
import com.openmason.engine.rendering.viewer.ViewerFrame;
import com.openmason.engine.rendering.viewer.ViewerPass;
import com.openmason.engine.rendering.viewer.ViewerPassOrder;
import com.openmason.engine.rendering.viewer.ViewerSettings;
import com.openmason.engine.rendering.viewer.passes.GridPass;
import com.openmason.engine.rendering.viewer.passes.ModelInstancePass;
import com.openmason.engine.rendering.viewer.scene.OmoModelLoader;
import com.openmason.engine.rig.JointPalette;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import java.util.stream.Stream;
import java.util.zip.ZipFile;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33C.*;

/**
 * The C++ editor's viewer draws what the engine model renderer draws (OpenMason #7): each model through
 * {@link ModelViewer} here, through {@code openmason --render} there, same camera and light, compared pixel by pixel.
 *
 * <p>Opt in with {@code -Dopenmason.editor.parity=true} after building the {@code editor} preset (the property may also name
 * the program). {@code -Dopenmason.editor.parity.assets=<resources folder>} takes a game's current assets instead of the
 * fixtures: those have smooth normals, skins and shape keys.
 */
class EditorShellParityGlTest {

    private static final int WIDTH = 480, HEIGHT = 360;
    private static final Path CENDA = Path.of("../openmason-engine/cenda").toAbsolutePath().normalize();
    private static final Path FIXTURES = Path.of("../test-fixtures/stonebreak/resources").toAbsolutePath().normalize();

    /** A picture to compare. {@code variant}, {@code state} may be empty. */
    private record Shot(Path file, String variant, String state, float time, boolean unrendered) {
        String name() {
            return file.getFileName() + (variant.isEmpty() ? "" : " " + variant) + (state.isEmpty() ? "" : " " + state)
                + (unrendered ? " unrendered" : "");
        }
    }

    private record Difference(int pixels, int most) {
    }

    @TempDir
    Path temp;
    private Path program;
    private long window;
    private final ShaderManager shaders = new ShaderManager();
    private ModelViewer viewer;

    @BeforeEach
    void open() {
        String wanted = System.getProperty("openmason.editor.parity", "");
        assumeTrue(!wanted.isBlank() && !wanted.equals("false"), "opt in with -Dopenmason.editor.parity=true");
        program = wanted.equals("true") ? CENDA.resolve("build/release/apps/editor/openmason") : Path.of(wanted);
        assertTrue(Files.isExecutable(program), "build it first: cmake --build --preset editor (" + program + ")");
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
        assertTrue(glfwInit());
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        window = glfwCreateWindow(16, 16, "parity", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        shaders.initialize();
        viewer = new ModelViewer(shaders, true, new ViewerSettings());
        viewer.initialize(WIDTH, HEIGHT);
        viewer.addPass(new GridPass());
    }

    @AfterEach
    void close() {
        if (window == 0) return;
        viewer.close();
        GL.setCapabilities(null);
        glfwDestroyWindow(window);
        glfwTerminate();
    }

    /** Entity containers: every shipped one, its variants, a moment of some clips, and one without textures. */
    @Test
    void containersLookAsInTheEngine() throws Exception {
        String assets = System.getProperty("openmason.editor.parity.assets", "");
        Path root = assets.isBlank() ? FIXTURES : Path.of(assets);
        List<Shot> shots = new ArrayList<>();
        try (Stream<Path> files = Files.walk(root.resolve("sbe"))) {
            for (Path file : files.filter(f -> f.toString().endsWith(".sbe")).sorted().toList()) {
                EntityModelSource source = read(file);
                shots.add(new Shot(file, "", "", 0, false));
                source.variantModels().keySet().forEach(v -> shots.add(new Shot(file, v, "", 0, false)));
                source.stateClips().keySet().stream().limit(2).forEach(s -> shots.add(new Shot(file, "", s, 0.37f, false)));
            }
        }
        shots.add(new Shot(shots.getFirst().file, "", "", 0, true));
        compare(shots, this::drawEntity);
    }

    /**
     * Bare models, too. The Java editor's viewport makes its triangles anew from the model's polygons, so a bent face or two
     * faces in one place may come out differently there than in a game. Where it does, the shell is on the game's side: it
     * differs from that viewport in the very pixels in which the engine does.
     */
    @Test
    void bareModelsLookAsInTheEngine() throws Exception {
        List<Shot> shots = new ArrayList<>();
        try (Stream<Path> files = Files.walk(FIXTURES)) {
            for (Path file : files.filter(f -> f.toString().endsWith(".sbe")).sorted().limit(12).toList()) {
                Path omo = temp.resolve(file.getFileName().toString().replace(".sbe", ".omo"));
                Files.write(omo, read(file).baseModel());
                shots.add(new Shot(omo, "", "", 0, false));
            }
        }
        List<BufferedImage> shell = compare(shots, this::drawEntity);
        int viewportDiffers = 0;
        for (int i = 0; i < shots.size(); i++) {
            BufferedImage viewport = draw(shots.get(i), this::drawEditable);
            Difference d = difference(viewport, shell.get(i));
            assertEquals(difference(viewport, draw(shots.get(i), this::drawEntity)), d, shots.get(i).name());
            if (d.pixels > 0) viewportDiffers++;
        }
        System.out.println("[parity] the Java viewport itself differs from the engine in " + viewportDiffers + " of " + shots.size());
    }

    // ---- both sides ----

    private interface Drawing {
        void draw(Shot shot, ViewerFrame frame) throws IOException;
    }

    /** The shell's pictures, each the same as {@code drawing}'s to the pixel. */
    private List<BufferedImage> compare(List<Shot> shots, Drawing drawing) throws Exception {
        List<BufferedImage> pictures = new ArrayList<>();
        List<Future<Path>> theirs = new ArrayList<>();
        List<String> wrong = new ArrayList<>();
        try (ExecutorService pool = Executors.newFixedThreadPool(4)) {
            for (int i = 0; i < shots.size(); i++) {
                Shot shot = shots.get(i);
                Path out = temp.resolve("shell-" + i + ".png");
                theirs.add(pool.submit(() -> render(shot, out)));
            }
            for (int i = 0; i < shots.size(); i++) {
                BufferedImage ours = draw(shots.get(i), drawing);
                pictures.add(ImageIO.read(theirs.get(i).get().toFile()));
                Difference d = difference(ours, pictures.getLast());
                if (d.pixels > 0) {
                    wrong.add(shots.get(i).name() + ": " + d.pixels + " pixels differ, by up to " + d.most);
                    ImageIO.write(ours, "png", keep(i + "-java.png"));
                    Files.copy(theirs.get(i).get(), keep(i + "-shell.png").toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
                }
            }
        }
        System.out.println("[parity] " + shots.size() + " pictures, " + wrong.size() + " differ");
        assertEquals(List.of(), wrong, "pictures in target/editor-parity");
        return pictures;
    }

    private static java.io.File keep(String name) throws IOException {
        return Files.createDirectories(Path.of("target/editor-parity")).resolve(name).toFile();
    }

    private Path render(Shot shot, Path out) throws Exception {
        float[] c = camera();
        List<String> command = new ArrayList<>(List.of(program.toString(), shot.file.toString(), "--render", out.toString(),
            "--config", temp.resolve("config").toString(), "--data", temp.resolve("data").toString(),
            "--size", WIDTH + "x" + HEIGHT, "--camera", c[0] + "," + c[1] + "," + c[2] + "," + c[3],
            "--target", c[4] + "," + c[5] + "," + c[6]));
        if (!shot.variant.isEmpty()) command.addAll(List.of("--variant", shot.variant));
        if (!shot.state.isEmpty()) command.addAll(List.of("--state", shot.state, "--time", String.valueOf(shot.time)));
        if (shot.unrendered) command.add("--unrendered");
        ProcessBuilder builder = new ProcessBuilder(command).redirectErrorStream(true);
        builder.environment().put("OPENMASON_PLUGINS_DIR", CENDA.resolve("tests/fixtures/editor/plugins").toString());
        Path log = Path.of(out + ".log");
        Process p = builder.redirectOutput(log.toFile()).start();
        assertTrue(p.waitFor(60, TimeUnit.SECONDS), "the shell hangs");
        assertEquals(0, p.exitValue(), () -> shot.name() + ": " + text(log));
        return out;
    }

    private static String text(Path file) {
        try {
            return Files.readString(file);
        } catch (IOException e) {
            return e.toString();
        }
    }

    /** Distance, pitch, yaw, field of view, target. */
    private static float[] camera() {
        return new float[] {3.7f, 21.3f, 214.9f, 47f, 0.05f, 0.8f, -0.1f};
    }

    private BufferedImage draw(Shot shot, Drawing drawing) {
        float[] c = camera();
        viewer.camera().setDistance(c[0]);
        viewer.camera().setPitch(c[1]);
        viewer.camera().setYaw(c[2]);
        viewer.camera().setFov(c[3]);
        viewer.camera().setTarget(new Vector3f(c[4], c[5], c[6]));
        IOException[] failed = new IOException[1];
        ViewerPass pass = new ViewerPass() {
            @Override
            public int order() {
                return ViewerPassOrder.CONTENT;
            }

            @Override
            public String name() {
                return "parity";
            }

            @Override
            public void render(ViewerFrame frame) {
                try {
                    drawing.draw(shot, frame);
                } catch (IOException e) {
                    failed[0] = e;
                }
            }
        };
        viewer.addPass(pass);
        viewer.render(0);
        viewer.removePass(pass);
        if (failed[0] != null) throw new java.io.UncheckedIOException(failed[0]);
        ByteBuffer pixels = BufferUtils.createByteBuffer(WIDTH * HEIGHT * 4);
        glBindTexture(GL_TEXTURE_2D, viewer.colorTexture());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        glBindTexture(GL_TEXTURE_2D, 0);
        assertEquals(GL_NO_ERROR, glGetError());
        BufferedImage out = new BufferedImage(WIDTH, HEIGHT, BufferedImage.TYPE_INT_RGB);
        for (int y = 0; y < HEIGHT; y++) {
            for (int x = 0; x < WIDTH; x++) {
                int at = ((HEIGHT - 1 - y) * WIDTH + x) * 4;
                out.setRGB(x, y, (pixels.get(at) & 255) << 16 | (pixels.get(at + 1) & 255) << 8 | pixels.get(at + 2) & 255);
            }
        }
        return out;
    }

    private static Difference difference(BufferedImage a, BufferedImage b) {
        assertEquals(a.getWidth(), b.getWidth());
        int pixels = 0, most = 0, drawn = 0;
        for (int y = 0; y < a.getHeight(); y++) {
            for (int x = 0; x < a.getWidth(); x++) {
                int p = a.getRGB(x, y), q = b.getRGB(x, y), d = 0;
                for (int shift = 0; shift < 24; shift += 8) d = Math.max(d, Math.abs((p >> shift & 255) - (q >> shift & 255)));
                if (d > 0) pixels++;
                most = Math.max(most, d);
                if ((p & 0xFFFFFF) != 0x33334C && (p & 0xFFFFFF) != 0x33334D) drawn++;
            }
        }
        assertTrue(drawn > 500, "an empty picture proves nothing");
        return new Difference(pixels, most);
    }

    // ---- the Java side ----

    private void drawEntity(Shot shot, ViewerFrame frame) throws IOException {
        EntityAsset asset = EntityModelLoader.build(shot.file.toString().endsWith(".omo")
            ? EntityModelSource.modelOnly("bare", Files.readAllBytes(shot.file)) : read(shot.file));
        EntityGeometry geometry = asset.geometryFor(shot.variant.isEmpty() ? EntityAsset.DEFAULT_VARIANT : shot.variant);
        Matrix4f view = frame.context().getCamera().getViewMatrix();
        Matrix4f projection = frame.context().getCamera().getProjectionMatrix();
        ClipLayers clip = ClipLayers.single(shot.state.isEmpty() ? null : asset.clipFor(shot.state), shot.time);
        JointPalette palette = ModelPoseSolver.pose(geometry, clip, new Matrix4f(), 0, 0, null, new JointPalette());
        List<EntityPart> parts = geometry.parts();
        long[] visible = new long[parts.size() / 64 + 1];
        for (int i = 0; i < parts.size(); i++) {
            if (parts.get(i).visible()) visible[i / 64] |= 1L << i;
        }
        ModelAppearance look = new ModelAppearance().setVisible(visible);
        try (UploadedModel model = UploadedModel.upload(geometry)) {
            frame.shaders().modelRenderer().drawLit(model.mesh(), model.plan(), shot.unrendered ? MaterialTextures.UNTEXTURED : model,
                palette, view, projection, shot.unrendered ? ModelLighting.preview(view, ModelInstancePass.UNRENDERED_GRAY)
                    : ModelLighting.preview(view), null, look);
        }
    }

    private void drawEditable(Shot shot, ViewerFrame frame) throws IOException {
        OmoModelLoader.Loaded loaded = new OmoModelLoader(new Textures()).load(shot.file);
        EditableModel model = loaded.renderer();
        Matrix4f view = frame.context().getCamera().getViewMatrix();
        model.render(frame.shaders().modelRenderer(), new Matrix4f(), view, frame.context().getCamera().getProjectionMatrix(),
            ModelLighting.preview(view));
        model.cleanup();
        glDeleteTextures(loaded.textureIds());
    }

    /** The container as its plugin's codec reads it: the base model, the variants', the states' clips. */
    private static EntityModelSource read(Path file) throws IOException {
        try (ZipFile zip = new ZipFile(file.toFile())) {
            JsonNode manifest = new ObjectMapper().readTree(bytes(zip, "manifest.json"));
            Map<String, byte[]> variants = new LinkedHashMap<>(), clips = new LinkedHashMap<>();
            for (JsonNode v : manifest.path("variants")) {
                byte[] model = bytes(zip, v.path("model").path("file").asText());
                if (model != null) variants.put(v.path("name").asText(), model);
            }
            for (JsonNode s : manifest.path("states")) {
                byte[] clip = bytes(zip, s.path("animation").path("file").asText());
                if (clip != null) clips.put(s.path("name").asText(), clip);
            }
            return new EntityModelSource(manifest.path("objectId").asText(), manifest.path("objectName").asText(),
                bytes(zip, manifest.path("omoFile").asText()), variants, clips, null, Map.of(), null);
        }
    }

    private static byte[] bytes(ZipFile zip, String entry) throws IOException {
        var found = entry.isEmpty() ? null : zip.getEntry(entry);
        if (found == null) return null;
        try (InputStream in = zip.getInputStream(found)) {
            return in.readAllBytes();
        }
    }

    private static final class Textures implements TextureUploader {
        @Override
        public int upload(byte[] png) {
            OmtCompositor.PngDecoder.Decoded d = decode(png);
            return uploadRgba(d.width(), d.height(), d.rgba());
        }

        @Override
        public int uploadRgba(int width, int height, byte[] rgba) {
            ByteBuffer pixels = BufferUtils.createByteBuffer(rgba.length);
            pixels.put(rgba).flip();
            int t = glGenTextures();
            glBindTexture(GL_TEXTURE_2D, t);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            glBindTexture(GL_TEXTURE_2D, 0);
            return t;
        }

        @Override
        public OmtCompositor.PngDecoder.Decoded decode(byte[] png) {
            try {
                BufferedImage image = ImageIO.read(new ByteArrayInputStream(png));
                byte[] rgba = new byte[image.getWidth() * image.getHeight() * 4];
                for (int i = 0; i < rgba.length / 4; i++) {
                    int argb = image.getRGB(i % image.getWidth(), i / image.getWidth());
                    rgba[i * 4] = (byte) (argb >> 16);
                    rgba[i * 4 + 1] = (byte) (argb >> 8);
                    rgba[i * 4 + 2] = (byte) argb;
                    rgba[i * 4 + 3] = (byte) (argb >>> 24);
                }
                return new OmtCompositor.PngDecoder.Decoded(image.getWidth(), image.getHeight(), rgba);
            } catch (IOException e) {
                throw new java.io.UncheckedIOException(e);
            }
        }
    }
}
