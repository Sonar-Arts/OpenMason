package com.openmason.engine.rendering.sky;

import com.openmason.engine.abi.SkyAbi;
import com.openmason.engine.abi.SkyAbi.msk_frame;
import com.openmason.engine.abi.SkyAbi.msk_sources;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.joml.Matrix4f;
import org.joml.Vector3f;

import java.io.IOException;
import java.io.InputStream;
import java.io.UncheckedIOException;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * Draws the sky dome with its sun, moon and stars: the FFM binding of {@code mason/sky.h} ({@code msk_*}). What the sky
 * looks like is the caller's {@link com.openmason.engine.atmosphere.SkyState}. GL thread only.
 */
public class SkyRenderer {

    private static final NativeApi API = SkyAbi.API;

    private static final String MOON = "/textures/sky/moon.png";

    /** {@code msk_frame}: the celestial state, the sky state, two matrices, then what is left. */
    private static final long FRAME_BYTES = msk_frame.BYTES;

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
            MemorySegment sources = msk_sources.allocate(call);
            msk_sources.set_vertex(sources, shader(call, "/shaders/sky/sky.vert"));
            msk_sources.set_fragment(sources, shader(call, "/shaders/sky/sky.frag"));
            msk_sources.set_fullscreen_vertex(sources, shader(call, "/shaders/postfx/fullscreen.vert"));
            msk_sources.set_transmittance(sources, shader(call, "/shaders/sky/atmosphere/transmittance_lut.frag"));
            msk_sources.set_multi_scatter(sources, shader(call, "/shaders/sky/atmosphere/multiscatter_lut.frag"));
            msk_sources.set_sky_view(sources, shader(call, "/shaders/sky/atmosphere/skyview_lut.frag"));
            msk_sources.set_moon(sources, call.allocateFrom(ValueLayout.JAVA_BYTE, moon));
            msk_sources.set_moon_size(sources, moon.length);
            sky = SkyAbi.msk_create(sources);
            if (sky.equals(MemorySegment.NULL)) throw new IllegalStateException("The sky: " + lastError());
        }
    }

    private static MemorySegment shader(Arena call, String path) {
        return call.allocateFrom(ShaderResourceLoader.load(path));
    }

    private static byte[] moon() {
        try (InputStream in = SkyRenderer.class.getResourceAsStream(MOON)) {
            if (in == null) throw new IOException("Moon texture not found: " + MOON);
            return in.readAllBytes();
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    private static String lastError() {
        return NativeApi.text(SkyAbi.msk_last_error());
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
        params.sky().writeTo(frame.asSlice(msk_frame.sky));
        projectionMatrix.getToAddress(frame.address() + msk_frame.projection);
        viewMatrix.getToAddress(frame.address() + msk_frame.view);
        RenderOrigin.toRender(cameraPosition, eye);
        float[] rest = {eye.x, eye.y, eye.z, params.time(), params.viewAltitude(), params.aureole()};
        msk_frame.set_eye(frame, 0, rest[0]);
        msk_frame.set_eye(frame, 1, rest[1]);
        msk_frame.set_eye(frame, 2, rest[2]);
        msk_frame.set_time(frame, rest[3]);
        msk_frame.set_view_altitude(frame, rest[4]);
        msk_frame.set_aureole(frame, rest[5]);
        msk_frame.set_tone_mapper(frame, toneMapper);
        if (SkyAbi.msk_draw(sky, frame) != 0) throw new IllegalStateException("The sky: " + lastError());
    }

    /** Deletes the GL objects. */
    public void cleanup() {
        if (sky == null) return;
        SkyAbi.msk_destroy(sky);
        sky = null;
        arena.close();
    }
}
