package com.openmason.main.systems.uiPreview;

import com.openmason.engine.ui.masonry.MasonryUI;
import com.openmason.engine.ui.rendering.GpuMasonryBackend;
import com.openmason.engine.ui.rendering.MasonryBackend;
import com.openmason.engine.ui.rendering.OffscreenFramebuffer;
import com.openmason.engine.ui.rendering.RasterMasonryBackend;
import com.openmason.engine.ui.rendering.RasterTextureUpload;
import com.openmason.engine.ui.rendering.UiRenderTarget;
import com.openmason.engine.ui.paint.Typeface;

import java.util.function.BiConsumer;

/**
 * Paints a Masonry frame offscreen, for the pictures the {@code ui_*} tools take: the same widget drawing code as the
 * game. Two paths, chosen per preview:
 * <ul>
 *   <li>{@link Path#GPU}: Skia on the GPU into an {@link OffscreenFramebuffer} (pixel-identical to
 *       the game window; GL state is captured and restored around the paint).</li>
 *   <li>{@link Path#RASTER}: Skia's CPU rasterizer, uploaded with {@code glTexSubImage2D}; the
 *       path that does not flicker in popped-out windows on Mesa/XWayland.</li>
 * </ul>
 * The painter first fills an opaque backdrop. GL thread only; {@link #close()} releases every GL and Skia object the
 * preview created.
 */
public final class MasonryPreview implements AutoCloseable {

    public enum Path { GPU, RASTER }

    /**
     * One Skia GPU context for every preview that shares it (the UI editor opens a runtime per
     * document): one resource cache and glyph atlas however many documents are open, instead of a
     * {@code DirectContext} each. Each preview keeps its own framebuffer and points the shared
     * backend at it for its paint. GL thread only, like everything here.
     */
    private static final class SharedGpu {
        final GpuMasonryBackend backend;
        final MasonryUI ui;
        int users;
        /** The framebuffer the backend's surface wraps now (the last preview that painted). */
        OffscreenFramebuffer surfaceOf;

        SharedGpu(Typeface typeface) {
            backend = new SharedTypefaceGpuBackend(typeface);
            backend.initialize(UiRenderTarget.offscreen(0, 1, 1, 1f));
            ui = new MasonryUI(backend);
        }
    }

    private static final java.util.Map<Typeface, SharedGpu> SHARED = new java.util.IdentityHashMap<>();

    private final Typeface typeface;
    private final boolean shareContext;
    private Path path;
    private SharedGpu shared;
    private GpuMasonryBackend gpu;
    private OffscreenFramebuffer framebuffer;
    private RasterMasonryBackend raster;
    private RasterTextureUpload upload;
    private MasonryUI ui;

    /** @param typeface shared typeface, owned by the caller and outliving the preview */
    public MasonryPreview(Typeface typeface, Path path) {
        this(typeface, path, false);
    }

    /**
     * @param shareContext on the GPU path, paint through one Skia context shared by every preview
     *                     created with the same typeface and this flag (many previews open at once)
     */
    public MasonryPreview(Typeface typeface, Path path, boolean shareContext) {
        this.typeface = typeface;
        this.path = path;
        this.shareContext = shareContext;
    }

    /** Previews that currently share a GPU context (tests, diagnostics). */
    public static int sharedContexts() {
        return SHARED.size();
    }

    public Path path() {
        return path;
    }

    /** A painted frame: its GL texture and the texture coordinates of the frame's far corner. */
    public record Frame(int texture, float u1, float v1) {
    }

    /**
     * Paints a {@code canvasW x canvasH} frame; the caller does with the texture what it likes.
     */
    public Frame paint(int canvasW, int canvasH, BiConsumer<MasonryUI, int[]> painter) {
        ensureBackend();
        int[] size = {canvasW, canvasH};
        if (path == Path.GPU) {
            boolean resized = framebuffer.ensureSize(canvasW, canvasH);
            if (resized || shared != null && shared.surfaceOf != framebuffer) {
                gpu.releaseTargetSurface(); // a shared backend last painted some other preview's framebuffer
            }
            if (shared != null) {
                shared.surfaceOf = framebuffer;
            }
            gpu.setTarget(framebuffer.target(1f));
            paint(painter, size, framebuffer.allocatedWidth(), framebuffer.allocatedHeight());
            return new Frame(framebuffer.textureId(), framebuffer.uvMaxX(), framebuffer.uvMaxY());
        }
        paint(painter, size, canvasW, canvasH);
        upload.upload(raster);
        return new Frame(upload.textureId(), upload.uvMaxX(), upload.uvMaxY());
    }

    @Override
    public void close() {
        releaseBackend();
    }

    private void paint(BiConsumer<MasonryUI, int[]> painter, int[] size, int frameW, int frameH) {
        if (raster != null && !raster.isAvailable()) {
            // A raster backend has no surface until a frame sizes it, and MasonryUI refuses to
            // begin a frame on an unavailable backend: allocate it first, or nothing ever paints.
            raster.beginFrame(frameW, frameH, 1f);
            raster.endFrame();
        }
        if (!ui.beginFrame(frameW, frameH, 1f)) {
            return;
        }
        try {
            painter.accept(ui, size);
        } finally {
            ui.endFrame();
        }
    }

    private void ensureBackend() {
        if (ui != null) {
            return;
        }
        MasonryBackend backend;
        if (path == Path.GPU && shareContext) {
            shared = SHARED.computeIfAbsent(typeface, SharedGpu::new);
            shared.users++;
            gpu = shared.backend;
            framebuffer = new OffscreenFramebuffer();
            ui = shared.ui;
            return;
        }
        if (path == Path.GPU) {
            gpu = new SharedTypefaceGpuBackend(typeface);
            gpu.initialize(UiRenderTarget.offscreen(0, 1, 1, 1f));
            framebuffer = new OffscreenFramebuffer();
            backend = gpu;
        } else {
            raster = new RasterMasonryBackend(typeface, false);
            upload = new RasterTextureUpload();
            backend = raster;
        }
        ui = new MasonryUI(backend);
    }

    private void releaseBackend() {
        if (shared != null) {
            if (shared.surfaceOf == framebuffer) {
                shared.backend.releaseTargetSurface(); // it wraps this preview's framebuffer
                shared.surfaceOf = null;
            }
            if (--shared.users == 0) {
                SHARED.remove(typeface);
                shared.ui.dispose();
                shared.backend.dispose();
            }
            shared = null;
            gpu = null;
            ui = null;
        }
        if (ui != null) {
            ui.dispose();
            ui = null;
        }
        if (gpu != null) {
            gpu.releaseTargetSurface();
            gpu.dispose();
            gpu = null;
        }
        if (framebuffer != null) {
            framebuffer.close();
            framebuffer = null;
        }
        if (raster != null) {
            raster.dispose();
            raster = null;
        }
        if (upload != null) {
            upload.close();
            upload = null;
        }
    }

    /** GPU backend that borrows the preview's typeface instead of owning one. */
    private static final class SharedTypefaceGpuBackend extends GpuMasonryBackend {
        private final Typeface shared;

        SharedTypefaceGpuBackend(Typeface shared) {
            this.shared = shared;
        }

        @Override
        public Typeface typeface() {
            return shared;
        }
    }
}
