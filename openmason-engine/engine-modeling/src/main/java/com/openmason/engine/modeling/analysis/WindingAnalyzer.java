package com.openmason.engine.modeling.analysis;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMesh;
import com.openmason.engine.modeling.editable.MeshImporter;

import java.util.ArrayList;
import java.util.Collection;
import java.util.Comparator;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

/**
 * GL-free winding / degeneracy / planarity validator for editable meshes.
 *
 * <p>SBO authoring history left shipped assets with mixed triangle winding
 * (see {@code StampNormalComputer}), so a face's cross-product normal cannot be
 * trusted to point outward. This analyzer derives a geometric ground truth per
 * face ({@code med_analyze_winding}, native) and compares the loop-winding (Newell) normal against it:
 *
 * <ol>
 *   <li><b>Closed manifold parts</b> (no boundary edges, no over-shared edges,
 *       non-trivial signed volume): a parity ray probe — cast from just outside
 *       the face along its Newell normal and count crossings with the rest of
 *       the part. Even crossings ⇒ the normal escapes ⇒ OUTWARD; odd ⇒ INWARD.
 *       Grazing hits retry with deterministically jittered rays.</li>
 *   <li><b>Open / zero-volume parts</b> (planes, sprite crosses): "outward" is
 *       undefined — faces are INDETERMINATE with a part-level reason, never an
 *       error. The one exception: faces lying flush on the part's AABB boundary
 *       (the voxel-block case) are judged against the AABB outward direction.</li>
 *   <li><b>Fallback</b> (parity inconclusive, or parts over the triangle cap):
 *       centroid-dot — sign of {@code n · (faceCentroid − partCentroid)}, with
 *       a dead zone reported as INDETERMINATE rather than guessed.</li>
 * </ol>
 *
 * <p>Face-id contract violations (one face id must map to one triangulated
 * simple polygon) are taken from {@link MeshImporter.ImportWarning}s captured
 * during import.
 */
public final class WindingAnalyzer {

    /** Geometric orientation of a face's winding normal. */
    public enum Orientation { OUTWARD, INWARD, INDETERMINATE }

    /**
     * Per-face verdict.
     *
     * @param method how the orientation was decided: {@code parity},
     *               {@code bbox_flush}, {@code centroid_dot}, {@code none}
     * @param normal unit Newell normal of the loop winding (zero for degenerate)
     */
    public record FaceResult(int faceId, Orientation orientation, String method,
                             float[] normal, float area,
                             boolean degenerate, boolean nonPlanar, boolean contractViolation) {
    }

    /**
     * Per-part report.
     *
     * @param indeterminateReason why orientation could not be decided part-wide
     *                            ({@code open_mesh}, {@code zero_volume},
     *                            {@code non_manifold}, {@code too_large}) or
     *                            {@code null} when the parity probe ran
     */
    public record PartReport(String part, int faceCount, int outward, int inward, int indeterminate,
                             boolean mixedWinding, boolean closed, float signedVolume,
                             String indeterminateReason, List<FaceResult> faces, List<String> hints) {

        public int[] invertedFaceIds() {
            return idsWhere(f -> f.orientation() == Orientation.INWARD && !f.degenerate());
        }

        public int[] degenerateFaceIds() {
            return idsWhere(FaceResult::degenerate);
        }

        public int[] nonPlanarFaceIds() {
            return idsWhere(FaceResult::nonPlanar);
        }

        public int[] contractViolationFaceIds() {
            return idsWhere(FaceResult::contractViolation);
        }

        private int[] idsWhere(java.util.function.Predicate<FaceResult> p) {
            return faces.stream().filter(p).mapToInt(FaceResult::faceId).sorted().toArray();
        }
    }

    private WindingAnalyzer() {
        // Static utility
    }

    /**
     * Convenience: import triangle soup (capturing contract-violation warnings)
     * and analyze the result.
     */
    public static PartReport analyzeSoup(String partName, float[] vertices,
                                         int[] indices, int[] triangleToFaceId) {
        List<MeshImporter.ImportWarning> warnings = new ArrayList<>();
        MeshImporter.ImportResult result =
                MeshImporter.importSoup(vertices, null, indices, triangleToFaceId, warnings::add);
        return analyze(partName, result.mesh(), warnings);
    }

    /**
     * Analyzes a mesh.
     *
     * @param importWarnings what its import complained about, or null: faces that broke the face-id contract, and faces
     *                       without area that did not make it into the mesh
     */
    public static PartReport analyze(String partName, EditableMesh mesh,
                                     Collection<MeshImporter.ImportWarning> importWarnings) {
        Set<Integer> violations = new HashSet<>();
        Set<Integer> skipped = new LinkedHashSet<>();
        for (MeshImporter.ImportWarning w : importWarnings != null ? importWarnings : List.<MeshImporter.ImportWarning>of()) {
            switch (w.kind()) {
                case BOUNDARY_WALK_FAILED -> violations.add(w.faceId());
                case DEGENERATE_FACE -> skipped.add(w.faceId());
                case CORRUPT_INDICES -> { }
            }
        }
        NativeModel.Winding winding = mesh.nativeModel().analyzeWinding();
        List<FaceResult> results = new ArrayList<>(winding.faces().size() + skipped.size());
        for (NativeModel.FaceWinding f : winding.faces()) {
            results.add(new FaceResult(f.face(), Orientation.values()[f.orientation()], METHODS[f.method()], f.normal(),
                    f.area(), f.degenerate(), f.nonPlanar(), violations.contains(f.face())));
        }
        for (int face : skipped) {
            results.add(new FaceResult(face, Orientation.INDETERMINATE, METHODS[0], new float[3], 0f, true, false,
                    violations.contains(face)));
        }
        results.sort(Comparator.comparingInt(FaceResult::faceId));

        int[] count = new int[Orientation.values().length];
        for (FaceResult r : results) if (!r.degenerate()) count[r.orientation().ordinal()]++;
        int outward = count[0];
        int inward = count[1];
        PartReport report = new PartReport(partName, results.size(), outward, inward, count[2], outward > 0 && inward > 0,
                winding.closed(), winding.volume(), REASONS[winding.reason()], List.copyOf(results), List.of());
        return new PartReport(partName, results.size(), outward, inward, count[2], report.mixedWinding(), report.closed(),
                report.signedVolume(), report.indeterminateReason(), report.faces(), hints(report));
    }

    /** By {@code MED_BY_*} and by {@code MED_SOLID} ... */
    private static final String[] METHODS = {"none", "parity", "centroid_dot", "bbox_flush"};
    private static final String[] REASONS = {null, "no_faces", "non_manifold", "open_mesh", "zero_volume", "too_large"};

    private static List<String> hints(PartReport r) {
        List<String> hints = new ArrayList<>();
        int[] inverted = r.invertedFaceIds();
        if (inverted.length > 0) {
            hints.add("part '" + r.part() + "': " + inverted.length + " face(s) wind inward "
                    + idsPreview(inverted)
                    + " — reverse those loops (script: replace each face loop with its reverse) "
                    + "or re-export from the source model");
        }
        int[] contract = r.contractViolationFaceIds();
        if (contract.length > 0) {
            hints.add("part '" + r.part() + "': face-id contract violated " + idsPreview(contract)
                    + " — one face id must map to one triangulated simple polygon; "
                    + "split the offending id(s) into one id per polygon");
        }
        int[] degenerate = r.degenerateFaceIds();
        if (degenerate.length > 0) {
            hints.add("part '" + r.part() + "': " + degenerate.length + " degenerate face(s) "
                    + idsPreview(degenerate) + " — near-zero area; delete or rebuild them");
        }
        if (r.indeterminateReason() != null && !"no_faces".equals(r.indeterminateReason())) {
            hints.add("part '" + r.part() + "': orientation is informational only ("
                    + r.indeterminateReason()
                    + ") — open or flat geometry has no defined outward side");
        }
        return List.copyOf(hints);
    }

    private static String idsPreview(int[] ids) {
        StringBuilder sb = new StringBuilder("[");
        int shown = Math.min(ids.length, 8);
        for (int i = 0; i < shown; i++) {
            if (i > 0) {
                sb.append(", ");
            }
            sb.append(ids[i]);
        }
        if (ids.length > shown) {
            sb.append(", …+").append(ids.length - shown);
        }
        return sb.append(']').toString();
    }
}
