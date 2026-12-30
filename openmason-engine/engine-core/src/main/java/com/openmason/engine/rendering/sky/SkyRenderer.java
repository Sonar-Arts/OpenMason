package com.openmason.engine.rendering.sky;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.joml.Matrix4f;
import org.joml.Vector3f;

import java.io.IOException;
import java.io.InputStream;
import java.io.UncheckedIOException;
import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * Draws the sky dome with its sun, moon and stars: the FFM binding of {@code mason/sky.h} ({@code msk_*}). What the sky
 * looks like is the caller's {@link com.openmason.engine.atmosphere.SkyState}. GL thread only.
 */
public class SkyRenderer {

    /** Must equal {@code MSK_ABI_VERSION} in sky.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final NativeApi API = NativeApi.open("Mason sky", "msk_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("msk_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle CREATE = API.function("msk_create", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle DESTROY = API.function("msk_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle DRAW = API.function("msk_draw", FunctionDescriptor.of(I32, ADDR, ADDR));

    /** In the order of {@code msk_sources}. */
    private static final String[] SHADERS = {"/shaders/sky/sky.vert", "/shaders/sky/sky.frag",
        "/shaders/postfx/fullscreen.vert", "/shaders/sky/atmosphere/transmittance_lut.frag",
        "/shaders/sky/atmosphere/multiscatter_lut.frag", "/shaders/sky/atmosphere/skyview_lut.frag"};
    private static final String MOON = "/textures/sky/moon.png";

    /** {@code msk_frame}: the celestial state, the sky state, two matrices, then what is left. */
    private static final long FRAME_BYTES = 496, SKY = 80, PROJECTION = 336, VIEW = 400, REST = 464;

    private final Arena arena = Arena.ofShared();
    private final MemorySegment frame = arena.allocate(FRAME_BYTES, 8);
    private final Vector3f eye = new Vector3f();
    private MemorySegment sky;
    private int toneMapper;

    public SkyRenderer() {
        API.require();
        CendaRender.requireGl();
        try (Arena call = Arena.ofConfined()) {
            byte[] moon = moon();
            MemorySegment sources = call.allocate(64, 8);
            for (int i = 0; i < SHADERS.length; i++) {
                sources.set(ADDR, i * 8L, call.allocateFrom(ShaderResourceLoader.load(SHADERS[i])));
            }
            sources.set(ADDR, 48, call.allocateFrom(ValueLayout.JAVA_BYTE, moon));
            sources.set(ValueLayout.JAVA_LONG, 56, moon.length);
            sky = (MemorySegment) CREATE.invokeExact(sources);
            if (sky.equals(MemorySegment.NULL)) throw new IllegalStateException("The sky: " + lastError());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static byte[] moon() {
        try (InputStream in = SkyRenderer.class.getResourceAsStream(MOON)) {
            if (in == null) throw new IOException("Moon texture not found: " + MOON);
            return in.readAllBytes();
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    private static String lastError() throws Throwable {
        return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
    }

    /**
     * The tone curve the final pass draws with ({@link com.openmason.engine.rendering.postfx.PostFxSettings#TONEMAPPER_ACES}
     * or {@code TONEMAPPER_AGX}): the hand-painted sky, the stars and the moon are painted as screen colour and go
     * back through its inverse, so the sky shows the colours painted whichever curve is on. Default ACES.
     */
    public void setToneMapper(int toneMapper) {
        this.toneMapper = toneMapper == 1 ? 1 : 0;
    }

    /**
     * Draws the sky into the bound framebuffer, where nothing is drawn yet.
     *
     * @param cameraPosition the camera in world space
     * @param params         this frame's sky
     */
    public void renderSky(Matrix4f projectionMatrix, Matrix4f viewMatrix, Vector3f cameraPosition, SkyParams params) {
        params.celestial().writeTo(frame);
        params.sky().writeTo(frame.asSlice(SKY));
        projectionMatrix.getToAddress(frame.address() + PROJECTION);
        viewMatrix.getToAddress(frame.address() + VIEW);
        RenderOrigin.toRender(cameraPosition, eye);
        float[] rest = {eye.x, eye.y, eye.z, params.time(), params.viewAltitude(), params.aureole()};
        MemorySegment.copy(rest, 0, frame, F32, REST, rest.length);
        frame.set(I32, REST + 24, toneMapper);
        try {
            if ((int) DRAW.invokeExact(sky, frame) != 0) throw new IllegalStateException("The sky: " + lastError());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Deletes the GL objects. */
    public void cleanup() {
        if (sky == null) return;
        try {
            DESTROY.invokeExact(sky);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        sky = null;
        arena.close();
    }
}
