package com.openmason.engine.entity.model;


import com.openmason.engine.format.mesh.ParsedFaceMapping;
import com.openmason.engine.format.mesh.ParsedMaterialData;
import com.openmason.engine.format.mesh.ParsedMeshData;
import com.openmason.engine.format.oma.OMAReader;
import com.openmason.engine.format.oma.ParsedAnimClip;
import com.openmason.engine.format.omo.CendaOmo;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.format.omo.OMOReader;
import com.openmason.engine.format.omo.OmoDocument;
import com.openmason.engine.format.oma.AnimationCompatibility;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Generic, entity-blind loader for entity models (moved from the game, #381; neutral input, #88).
 *
 * <p>Builds a render-ready {@link EntityAsset} from a neutral {@link EntityModelSource} (OMO models,
 * OMANIM clips, shared sound/FX data): the geometry natively ({@link NativeModelLoad}), the clips with {@link OMAReader}. The
 * engine reads bare {@code .omo} files itself; any other container is unpacked by the
 * {@link EntityModelImporter} its format codec registered with
 * {@link com.openmason.engine.format.spi.Formats} (a game's entity container). Results
 * loaded by path are cached, so each file is decoded only once. The loader has no knowledge of which
 * entity a model describes; entity-specific glue (which path to load, AI-state → clip-state mapping)
 * lives with the entity.
 *
 * <p>Resources are read through the caller's {@link ResourceOpener}: under JPMS the engine cannot
 * see another module's resources, so the module that owns them passes its own lookup
 * ({@code MyGame.class::getResourceAsStream}).
 *
 * <p>Decoding is GL-free (textures are decoded to {@code byte[]}), so loading may happen on any
 * thread; the renderer performs GPU upload separately.
 */
public final class EntityModelLoader {

    private static final Logger logger = LoggerFactory.getLogger(EntityModelLoader.class);

    /** The extension the engine reads without an importer. */
    public static final String OMO_EXTENSION = ".omo";

    private static final Map<String, EntityAsset> CACHE = new ConcurrentHashMap<>();

    /** The calling module's resource lookup ({@code Class::getResourceAsStream}); null = absent. */
    @FunctionalInterface
    public interface ResourceOpener {
        InputStream open(String resourcePath) throws IOException;
    }

    private EntityModelLoader() {
        throw new UnsupportedOperationException("Utility class");
    }

    /**
     * Loads (or returns the cached) entity asset for a resource, cached by path. The resource is a
     * bare {@code .omo} or a container a registered {@link EntityModelImporter} reads.
     *
     * @param resourcePath absolute resource path, e.g. {@code /entities/cow.<ext>}
     * @param opener       the owning module's resource lookup
     * @throws IllegalStateException if the resource is missing, has no importer or cannot be decoded
     */
    public static EntityAsset load(String resourcePath, ResourceOpener opener) {
        return loadResource(resourcePath, opener);
    }

    /**
     * Loads (or returns the cached) attachable accessory asset from a file on disk (a game's
     * attachment system): a bare {@code .omo} (single variant, clipless) or any container a
     * registered {@link EntityModelImporter} reads (attachments render its default variant at rest
     * pose).
     *
     * @throws IllegalStateException if the file is missing, has no importer or cannot be decoded
     */
    public static EntityAsset loadAttachable(java.nio.file.Path file) {
        String key = file.toAbsolutePath().toString();
        return CACHE.computeIfAbsent(key, k -> {
            try (InputStream in = java.nio.file.Files.newInputStream(file)) {
                return decode(k, in);
            } catch (IOException e) {
                throw new IllegalStateException("Failed to load attachable asset: " + k, e);
            }
        });
    }

    /**
     * Resource twin of {@link #loadAttachable(java.nio.file.Path)}.
     *
     * @param resourcePath absolute resource path, e.g. {@code /models/accessories/mustache.omo}
     * @param opener       the owning module's resource lookup
     * @throws IllegalStateException if the resource is missing or cannot be decoded
     */
    public static EntityAsset loadAttachableResource(String resourcePath, ResourceOpener opener) {
        return loadResource(resourcePath, opener);
    }

    /** True when {@code fileName} is a bare OMO or has a registered {@link EntityModelImporter}. */
    public static boolean canLoad(String fileName) {
        return fileName != null && (fileName.toLowerCase(java.util.Locale.ROOT).endsWith(OMO_EXTENSION)
                || importerFor(fileName) != null);
    }

    /** Every extension {@link #loadAttachable} reads: {@code .omo} plus each importer's. */
    public static List<String> loadableExtensions() {
        List<String> out = new ArrayList<>();
        for (var codec : com.openmason.engine.format.spi.Formats.codecs()) {
            if (codec instanceof EntityModelImporter) {
                out.addAll(codec.extensions());
            }
        }
        out.add(OMO_EXTENSION);
        return List.copyOf(out);
    }

    /**
     * The neutral source of a container file, through its registered importer (a bare {@code .omo}
     * becomes a model-only source).
     *
     * @throws IOException when the file cannot be read, or no importer reads it
     */
    public static EntityModelSource importSource(java.nio.file.Path file) throws IOException {
        try (InputStream in = java.nio.file.Files.newInputStream(file)) {
            return importSource(file.toAbsolutePath().toString(), in);
        }
    }

    /** Builds the asset {@code source} describes (not cached). */
    public static EntityAsset build(EntityModelSource source) throws IOException {
        // Variants: the base OMO is the Default appearance; each further variant supplies its own
        // retextured OMO.
        Map<String, EntityGeometry> variants = new LinkedHashMap<>();
        variants.put(EntityAsset.DEFAULT_VARIANT, buildGeometry(source.baseModel()));
        for (Map.Entry<String, byte[]> variant : source.variantModels().entrySet()) {
            if (variant.getValue() != null) {
                variants.put(variant.getKey(), buildGeometry(variant.getValue()));
            }
        }

        // States: clips are played against the variant geometry.
        OMAReader omaReader = new OMAReader();
        List<String> basePartIds = partIds(variants.get(EntityAsset.DEFAULT_VARIANT));
        Map<String, ParsedAnimClip> clips = new LinkedHashMap<>();
        for (Map.Entry<String, byte[]> state : source.stateClips().entrySet()) {
            if (state.getValue() == null) continue;
            ParsedAnimClip clip = omaReader.read(state.getValue());
            clips.put(state.getKey(), clip);

            AnimationCompatibility.Result compat =
                    AnimationCompatibility.check(clip.requiredParts(), basePartIds);
            if (!compat.isCompatible()) {
                logger.warn("Entity '{}' state '{}' clip animates parts missing from the model: {}",
                        source.displayName(), state.getKey(), compat.describeMissing());
            }
        }

        Map<String, byte[]> clipBytes = new LinkedHashMap<>();
        for (Map.Entry<String, byte[]> state : source.stateClips().entrySet()) {
            if (state.getValue() != null) clipBytes.put(state.getKey(), state.getValue());
        }
        return new EntityAsset(source.objectId(), variants, clips,
                source.sounds(), source.soundBytes(), source.fx(), source.character(), clipBytes);
    }

    private static EntityAsset loadResource(String resourcePath, ResourceOpener opener) {
        return CACHE.computeIfAbsent(resourcePath, k -> {
            try (InputStream in = opener.open(k)) {
                if (in == null) {
                    throw new IllegalStateException("Entity model resource not found: " + k);
                }
                return decode(k, in);
            } catch (IOException e) {
                throw new IllegalStateException("Failed to load entity model: " + k, e);
            }
        });
    }

    private static EntityAsset decode(String sourceId, InputStream in) throws IOException {
        EntityModelSource source = importSource(sourceId, in);
        EntityAsset asset = build(source);
        logger.info("Loaded entity model '{}' ({}) from {}: {} variant(s), {} animation state(s), {} sound def(s)",
                source.displayName(), source.objectId(), sourceId, asset.variants().size(), asset.clips().size(),
                source.sounds() != null ? source.sounds().sounds().size() : 0);
        return asset;
    }

    /**
     * The neutral source of container bytes, through the importer registered for {@code sourceId}'s
     * extension (a bare {@code .omo} becomes a model-only source).
     *
     * @throws IOException when the bytes cannot be read, or no importer reads the extension
     */
    public static EntityModelSource importSource(String sourceId, InputStream in) throws IOException {
        if (sourceId.toLowerCase(java.util.Locale.ROOT).endsWith(OMO_EXTENSION)) {
            return EntityModelSource.modelOnly(sourceId, in.readAllBytes());
        }
        EntityModelImporter importer = importerFor(sourceId);
        if (importer == null) {
            throw new IOException("No entity model importer is registered for " + sourceId
                    + " (readable: " + loadableExtensions() + ")");
        }
        return importer.importEntity(sourceId, in);
    }

    private static EntityModelImporter importerFor(String fileName) {
        return com.openmason.engine.format.spi.Formats.forFileName(fileName)
                .filter(c -> c instanceof EntityModelImporter)
                .map(c -> (EntityModelImporter) c)
                .orElse(null);
    }

    private static List<String> partIds(EntityGeometry geometry) {
        List<String> ids = new ArrayList<>();
        if (geometry != null) {
            // Clips may key any joint: parts and bones.
            for (var joint : geometry.rig().joints()) {
                ids.add(joint.id());
            }
        }
        return ids;
    }

    /**
     * Render-ready geometry of an OMO that was read already, for callers with a {@link OMOReader.ReadResult} in hand (e.g. an
     * animated-block renderer, which gets per-state OMOs from a block model).
     */
    public static EntityGeometry buildGeometry(OMOReader.ReadResult omo) throws IOException {
        try (OmoDocument doc = documentOf(omo)) {
            return NativeModelLoad.load(doc);
        }
    }

    private static EntityGeometry buildGeometry(byte[] omoBytes) throws IOException {
        try (OmoDocument doc = OmoDocument.read(omoBytes)) {
            return NativeModelLoad.load(doc);
        }
    }

    /** What the loader reads of a document, put back into one. */
    private static OmoDocument documentOf(OMOReader.ReadResult omo) throws IOException {
        ParsedMeshData mesh = omo.meshData();
        if (mesh == null || !mesh.hasGeometry()) throw new IOException("OMO model has no mesh geometry");
        if (!CendaOmo.isAvailable()) throw new IOException(CendaOmo.unavailableReason());
        OmoDocument doc = OmoDocument.create();
        try {
            if (omo.document() != null) doc.setObjectName(omo.document().objectName());
            doc.setMesh(new OMOFormat.MeshData(mesh.vertices(), mesh.texCoords(), mesh.indices(), mesh.triangleToFaceId(),
                    mesh.uvMode()));
            List<OMOFormat.FaceMappingEntry> mappings = new ArrayList<>(omo.faceMappings().size());
            for (ParsedFaceMapping m : omo.faceMappings()) {
                mappings.add(new OMOFormat.FaceMappingEntry(m.faceId(), m.materialId(), 0, 0, 1, 1, 0, false));
            }
            doc.setFaceMappings(mappings);
            List<OMOFormat.MaterialEntry> materials = new ArrayList<>(omo.materials().size());
            for (ParsedMaterialData m : omo.materials()) {
                String file = m.texturePng() == null ? null : "material_" + materials.size() + ".png";
                if (file != null) doc.setMaterialImage(file, m.texturePng());
                materials.add(new OMOFormat.MaterialEntry(m.materialId(), m.name(), file, m.renderLayer(), m.emissive(),
                        m.tintColor(), m.baseColor()));
            }
            doc.setMaterials(materials);
            doc.setParts(omo.parts());
            doc.setBones(omo.bones());
            doc.setAttachmentPoints(omo.attachmentPoints());
            if (omo.skin() != null) doc.setSkin(omo.skin());
            if (omo.shading() != null) doc.setShading(omo.shading());
            doc.setVertexGroups(omo.vertexGroups());
            doc.setMorphs(omo.morphs());
            return doc;
        } catch (RuntimeException e) {
            doc.close();
            throw e;
        }
    }
}
