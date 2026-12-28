package com.openmason.engine.rendering.particles.omfx;
import com.openmason.engine.rendering.particles.FxSystem;
import com.openmason.engine.rendering.particles.ParticleEffect;
import com.openmason.engine.rendering.particles.wire.FxWire;
import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.io.IOException;
import java.lang.foreign.MemorySegment;
import java.nio.file.Files;
import java.nio.file.InvalidPathException;
import java.nio.file.Path;
import java.util.Collection;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Objects;
import java.util.Set;
import java.util.function.ToIntFunction;

/**
 * Brings {@code .omfx} v1 particle libraries ({@code openmason.particles} JSON: a flat list of single-layer effects)
 * into v2 documents (OM #101). Every effect becomes a <b>single-emitter system</b> that plays exactly as the effect
 * did ({@link FxSystem#of}): a rate effect emits until stopped, a burst effect (rate 0) fires
 * {@link Options#burstCount} particles once. Sub-emitter targets stay inside the system that uses them and also
 * become systems of their own.
 *
 * <p><b>Sprites.</b> A texture name whose image the {@link SpriteSource} can supply is embedded under the same name
 * (so the effect is unchanged); a name it cannot supply stays external, for the host to resolve, with a warning.
 * Libraries from before OM #97 used atlas frame numbers ({@code "sprite": "atlas", "frames": {start, count,
 * animate}}); with the atlas image ({@link Atlas}) each frame becomes its own embedded sprite
 * ({@code atlas-<frame>}), without it the effect falls back to the procedural soft disc, with a warning.
 */
public final class OmfxMigration {

    /** Name prefix of sprites cut from a legacy atlas. */
    public static final String ATLAS_SPRITE_PREFIX = "atlas-";

    private OmfxMigration() {
    }

    /** Supplies the encoded image (PNG or OMT bytes) behind a v1 texture name, or null when there is none. */
    @FunctionalInterface
    public interface SpriteSource {
        byte[] load(String name) throws IOException;

        /** Supplies nothing: every texture name stays external. */
        SpriteSource NONE = name -> null;
    }

    /**
     * A legacy sprite atlas: frame {@code f} is column {@code f % columns}, row {@code f / columns}, row 0 at the
     * image top, each cell {@code width / columns × height / rows} pixels.
     */
    public record Atlas(byte[] image, int columns, int rows) {
        public Atlas {
            Objects.requireNonNull(image, "image");
            if (columns < 1 || rows < 1) {
                throw new IllegalArgumentException("atlas grid must be at least 1x1");
            }
            image = image.clone();
        }
    }

    /**
     * How to migrate.
     *
     * @param author     author written into every document
     * @param sprites    where texture images come from
     * @param atlas      the legacy atlas, or null
     * @param burstCount particles a burst effect's emitter fires (see {@link #defaultBurst})
     */
    public record Options(String author, SpriteSource sprites, Atlas atlas, ToIntFunction<ParticleEffect> burstCount) {
        public Options {
            author = author == null ? "" : author;
            sprites = sprites == null ? SpriteSource.NONE : sprites;
            burstCount = burstCount == null ? OmfxMigration::defaultBurst : burstCount;
        }

        /** No author, no images, no atlas, default bursts. */
        public static Options defaults() {
            return new Options("", SpriteSource.NONE, null, null);
        }

        public Options withSprites(SpriteSource source) {
            return new Options(author, source, atlas, burstCount);
        }

        public Options withAtlas(Atlas a) {
            return new Options(author, sprites, a, burstCount);
        }

        public Options withAuthor(String name) {
            return new Options(name, sprites, atlas, burstCount);
        }
    }

    /** The migrated documents (in the library's effect order) and what could not be carried over exactly. */
    public record Result(List<OmfxDocument> documents, List<String> warnings) {
        public Result {
            documents = List.copyOf(documents);
            warnings = List.copyOf(warnings);
        }

        /** The document whose id is {@code id}, or null. */
        public OmfxDocument document(String id) {
            for (OmfxDocument d : documents) {
                if (d.id().equals(id)) {
                    return d;
                }
            }
            return null;
        }
    }

    /**
     * The burst a migrated burst effect fires: 60 particles, or 1 when it has sub-emitters (a firework rocket) —
     * the Particle Editor preview's rule, so a migrated effect looks as it did there.
     */
    public static int defaultBurst(ParticleEffect effect) {
        return effect.subEmitters().isEmpty() ? 60 : 1;
    }

    /**
     * Texture names as the v1 Particle Editor stored them: image files relative to the library's folder
     * ({@code baseDir}, null = only absolute names) or absolute.
     */
    public static SpriteSource files(Path baseDir) {
        Path base = baseDir == null ? null : baseDir.toAbsolutePath().normalize();
        return name -> {
            Path p;
            try {
                p = Path.of(name);
            } catch (InvalidPathException e) {
                return null;
            }
            if (!p.isAbsolute()) {
                if (base == null) {
                    return null;
                }
                p = base.resolve(p);
            }
            p = p.normalize();
            return Files.isRegularFile(p) ? Files.readAllBytes(p) : null;
        };
    }

    /** Reads either version: a v2 archive as one document, a v1 library migrated. */
    public static Result load(byte[] bytes, Options options) throws IOException {
        if (OmfxCodec.isArchive(bytes)) {
            return new Result(List.of(OmfxCodec.read(bytes)), List.of());
        }
        return fromV1(bytes, options);
    }

    /** Migrates a v1 {@code openmason.particles} document. Malformed input fails with a reason. */
    public static Result fromV1(byte[] json, Options options) throws IOException {
        Objects.requireNonNull(options, "options");
        // First what the library needs, then the documents from what the host has of it.
        Collection<ParticleEffect> effects = FxWire.effects(new FxWire.Reader(migrate(json, options, null, null)),
                name -> null).values();
        Set<String> names = new LinkedHashSet<>();
        effects.forEach(e -> names.addAll(e.textures()));
        byte[] images = FxWire.encode(names, (w, all) -> w.list(all, (x, name) -> image(x.put(name), name, options.sprites())));
        int[] bursts = effects.stream().mapToInt(options.burstCount()).toArray();
        FxWire.Reader made = new FxWire.Reader(migrate(json, options, images, bursts));
        return new Result(made.list(r -> FxWire.document(r, e -> e)), made.list(FxWire.Reader::text));
    }

    private static byte[] migrate(byte[] json, Options options, byte[] images, int[] bursts) throws IOException {
        byte[] atlas = options.atlas() == null ? null : FxWire.encode(options.atlas(),
                (w, a) -> w.put(a.image()).put(a.columns()).put(a.rows()));
        return ParticleApi.read(arena -> {
            MemorySegment text = ParticleApi.segment(arena, json), author = arena.allocateFrom(options.author());
            MemorySegment sheet = atlas == null ? MemorySegment.NULL : ParticleApi.segment(arena, atlas);
            MemorySegment found = images == null ? MemorySegment.NULL : ParticleApi.segment(arena, images);
            MemorySegment counts = bursts == null ? MemorySegment.NULL : arena.allocateFrom(ParticleApi.I32, bursts);
            return (MemorySegment) ParticleApi.MIGRATE.invokeExact(text, (long) json.length, author, sheet,
                    atlas == null ? 0L : (long) atlas.length, found, images == null ? 0L : (long) images.length, counts,
                    bursts == null ? 0 : bursts.length);
        });
    }

    /** What the host has of a texture: its bytes, nothing, or why they cannot be read. */
    private static void image(FxWire.Writer w, String name, SpriteSource source) {
        final int found = 0, missing = 1, failed = 2;
        try {
            byte[] bytes = source.load(name);
            w.put(bytes == null ? missing : found).put(bytes == null ? new byte[0] : bytes).put("");
        } catch (IOException | RuntimeException e) {
            w.put(failed).put(new byte[0]).put(String.valueOf(e.getMessage()));
        }
    }
}
