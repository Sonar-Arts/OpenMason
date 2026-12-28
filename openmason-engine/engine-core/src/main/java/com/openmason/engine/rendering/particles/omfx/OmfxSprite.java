package com.openmason.engine.rendering.particles.omfx;
import com.openmason.engine.format.omt.TextureBytes;
import com.openmason.engine.rendering.particles.ParticleImage;
import com.openmason.engine.rendering.particles.wire.FxWire;
import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.io.IOException;
import java.lang.foreign.MemorySegment;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.Objects;

import static com.openmason.engine.rendering.particles.wire.ParticleApi.I32;

/**
 * A sprite image embedded in an {@code .omfx} document (OM #101): the pixels behind a texture name an effect lists
 * ({@link com.openmason.engine.rendering.particles.ParticleEffect#textures}). The bytes are kept exactly as stored —
 * a PNG, or an OMT layer stack that is flattened when the sprite is decoded.
 *
 * @param name  the texture name effects use
 * @param bytes the PNG or OMT file bytes
 */
public record OmfxSprite(String name, byte[] bytes) {

    /** How the bytes are encoded. */
    public enum Kind {
        PNG("png"),
        OMT("omt");

        /** File extension used for the archive entry. */
        public final String extension;

        Kind(String extension) {
            this.extension = extension;
        }
    }

    public OmfxSprite(String name, byte[] bytes) {
        this.name = Objects.requireNonNull(name, "name");
        this.bytes = Objects.requireNonNull(bytes, "bytes").clone();
        FxWire.check(FxWire.Kind.SPRITE, this, (w, s) -> w.put(s.name).put(new byte[0]));
    }

    /** The stored bytes (a copy). */
    @Override
    public byte[] bytes() {
        return bytes.clone();
    }

    /** PNG when the bytes carry the PNG signature, else OMT. */
    public Kind kind() {
        return TextureBytes.isPng(bytes) ? Kind.PNG : Kind.OMT;
    }

    /** Decodes the image (an OMT's visible layers flattened). */
    public ParticleImage decode() throws IOException {
        byte[] wire = FxWire.encode(this, FxWire::put);
        int[] size = new int[2];
        byte[] rgba = ParticleApi.read(arena -> {
            MemorySegment w = ParticleApi.segment(arena, wire), n = arena.allocate(I32, 2);
            MemorySegment made = (MemorySegment) ParticleApi.SPRITE_DECODE.invokeExact(w, (long) wire.length, n, n.asSlice(4));
            size[0] = n.get(I32, 0);
            size[1] = n.get(I32, 4);
            return made;
        });
        int[] pixels = new int[size[0] * size[1]];
        ByteBuffer.wrap(rgba).asIntBuffer().get(pixels); // R G B A in memory = 0xRRGGBBAA big-endian
        return new ParticleImage(size[0], size[1], pixels);
    }

    @Override
    public boolean equals(Object o) {
        return this == o || o instanceof OmfxSprite s && name.equals(s.name) && Arrays.equals(bytes, s.bytes);
    }

    @Override
    public int hashCode() {
        return 31 * name.hashCode() + Arrays.hashCode(bytes);
    }

    @Override
    public String toString() {
        return "OmfxSprite[" + name + ", " + kind() + ", " + bytes.length + " bytes]";
    }
}
