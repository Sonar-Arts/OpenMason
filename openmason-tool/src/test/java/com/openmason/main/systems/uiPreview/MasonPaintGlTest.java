package com.openmason.main.systems.uiPreview;

import com.openmason.engine.ui.paint.MasonPaint;
import io.github.humbleui.skija.BackendRenderTarget;
import io.github.humbleui.skija.Canvas;
import io.github.humbleui.skija.ColorSpace;
import io.github.humbleui.skija.ColorType;
import io.github.humbleui.skija.DirectContext;
import io.github.humbleui.skija.FramebufferFormat;
import io.github.humbleui.skija.Paint;
import io.github.humbleui.skija.Picture;
import io.github.humbleui.skija.PictureRecorder;
import io.github.humbleui.skija.Surface;
import io.github.humbleui.skija.SurfaceOrigin;
import io.github.humbleui.types.RRect;
import io.github.humbleui.types.Rect;
import org.junit.jupiter.api.AfterAll;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;
import org.lwjgl.glfw.GLFW;
import org.lwjgl.opengl.GL;

import java.lang.foreign.MemorySegment;
import java.nio.ByteBuffer;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * OpenMason #4: MasonPaint's GL backend against Skija's on the same context (opt in with
 * {@code -Dopenmason.paint.gl=true}; needs a display). The same picture is painted into two identical
 * framebuffers, one through Skija ({@code DirectContext.makeGL}, as {@code SkiaGlRenderer} wraps its target) and
 * one through MasonPaint ({@code mp_gl_*}, GL entry points resolved through GLFW). Same Skia, same driver, same
 * target: the framebuffers must hold the same pixels.
 */
class MasonPaintGlTest {

    private static final int W = 320, H = 200;
    private static long window;

    @BeforeAll
    static void context() {
        assumeTrue(Boolean.getBoolean("openmason.paint.gl"), "opt in with -Dopenmason.paint.gl=true");
        assumeTrue(MasonPaint.isAvailable(), "MasonPaint not built: " + MasonPaint.unavailableReason());
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "MasonPaint GL test", 0, 0);
        assertNotEquals(0L, window, "no GL 3.3 core context");
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
    }

    @AfterAll
    static void release() {
        if (window != 0) {
            glfwDestroyWindow(window);
            glfwTerminate();
        }
    }

    /** An RGBA8 colour texture with a depth-stencil renderbuffer (8 stencil bits), complete. */
    private static int framebuffer() {
        int fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        int tex = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, (ByteBuffer) null);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        int rbo = glGenRenderbuffers();
        glBindRenderbuffer(GL_RENDERBUFFER, rbo);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rbo);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return fbo;
    }

    private static byte[] read(int fbo) {
        ByteBuffer buf = org.lwjgl.BufferUtils.createByteBuffer(W * H * 4);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, buf);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        byte[] out = new byte[W * H * 4];
        buf.get(out);
        return out;
    }

    /** Anti-aliased shapes, a clip that needs the stencil, translucency over an opaque ground. */
    private static byte[] scene() {
        try (PictureRecorder recorder = new PictureRecorder()) {
            Canvas c = recorder.beginRecording(Rect.makeWH(W, H));
            c.clear(0xFF203040);
            try (Paint p = new Paint().setAntiAlias(true)) {
                p.setColor(0xF04E4E4E);
                c.drawRRect(RRect.makeXYWH(20.5f, 15.25f, 180f, 120f, 9f), p);
                c.save();
                c.translate(W / 2f, H / 2f);
                c.rotate(12f);
                c.translate(-W / 2f, -H / 2f);
                c.clipRRect(RRect.makeXYWH(60f, 40f, 200f, 110f, 30f), true);
                p.setColor(0xFFFFDC64);
                c.drawCircle(150f, 100f, 70f, p);
                p.setColor(0x8033AAFF);
                c.drawRect(Rect.makeXYWH(100f, 30f, 150f, 150f), p);
                c.restore();
                p.setColor(0xFFE02020).setStrokeWidth(2.5f).setMode(io.github.humbleui.skija.PaintMode.STROKE);
                c.drawLine(10f, 190f, 310f, 12f, p);
            }
            try (Picture picture = recorder.finishRecordingAsPicture()) {
                return picture.serializeToData().getBytes();
            }
        }
    }

    @Test
    void theGlBackendPaintsWhatSkijaPaintsOnTheSameContext() {
        byte[] skp = scene();
        int javaFbo = framebuffer(), nativeFbo = framebuffer();

        try (DirectContext context = DirectContext.makeGL();
             BackendRenderTarget target = BackendRenderTarget.makeGL(W, H, 0, 8, javaFbo, FramebufferFormat.GR_GL_RGBA8);
             Surface surface = Surface.wrapBackendRenderTarget(context, target, SurfaceOrigin.BOTTOM_LEFT,
                 ColorType.RGBA_8888, ColorSpace.getSRGB());
             Picture picture = Picture.makeFromData(io.github.humbleui.skija.Data.makeFromBytes(skp))) {
            surface.getCanvas().drawPicture(picture);
            context.flush();
            context.submit(true);
        }
        byte[] expected = read(javaFbo);

        // Skija left its own GL state behind; MasonPaint starts from a fresh context object, which assumes nothing.
        MemorySegment getProc = MemorySegment.ofAddress(GLFW.Functions.GetProcAddress);
        try (MasonPaint.GlContext context = MasonPaint.GlContext.create(getProc)) {
            try (MasonPaint.Surface surface = context.wrap(W, H, nativeFbo, false)) {
                surface.drawPicture(skp);
                surface.flush();
            }
        }
        glFinish();
        byte[] actual = read(nativeFbo);

        int differing = 0, maxDelta = 0, painted = 0;
        for (int i = 0; i < expected.length; i += 4) {
            boolean same = true;
            for (int ch = 0; ch < 4; ch++) {
                int d = Math.abs((expected[i + ch] & 0xFF) - (actual[i + ch] & 0xFF));
                if (d != 0) same = false;
                maxDelta = Math.max(maxDelta, d);
            }
            if (!same) differing++;
            if ((expected[i] & 0xFF) != 0x20 || (expected[i + 1] & 0xFF) != 0x30) painted++;
        }
        System.out.println("[mason-paint] GL " + W + "x" + H + ": " + differing + " of " + (W * H) + " pixels differ"
            + (differing == 0 ? "" : " (max channel delta " + maxDelta + ")") + ", " + painted + " off the backdrop");
        assertTrue(painted > W * H / 10, "the scene barely painted (" + painted + " pixels)");
        assertEquals(0, differing, "max channel delta " + maxDelta);
    }
}
