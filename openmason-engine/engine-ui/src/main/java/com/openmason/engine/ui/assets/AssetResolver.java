package com.openmason.engine.ui.assets;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiFormat;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.omui.UiDependency.Kind;
import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.io.WireTypes;
import com.openmason.engine.format.sbui.SbuiArchive;
import com.openmason.engine.format.sbui.SbuiManifest.SbuiDependency;
import com.openmason.engine.format.sbui.SbuiFormat;

import java.lang.reflect.Type;
import java.util.Collection;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Resolves dependency ids through one document's dependency table (precedence:
 * {@code openmason-engine/docs/ui-program/ui-asset-resolution.md} section 3). The rules are native; this holds the
 * table and the bytes, of which only hashes cross.
 */
public final class AssetResolver {

    private static final Type FOUND_LIST = WireTypes.list(Found.class);

    private final String table; // the entry the rows are from
    private final Map<String, AssetRow> rows = new LinkedHashMap<>();
    private final Map<String, UiBytes> document;
    private final Map<String, UiBytes> exported;
    private final List<AssetSource> sources;

    private AssetResolver(String table, List<AssetRow> rows, Map<String, UiBytes> document,
                          Map<String, UiBytes> exported, List<? extends AssetSource> sources) {
        this.table = table;
        rows.forEach(r -> this.rows.put(r.id(), r));
        this.document = document;
        this.exported = exported;
        this.sources = List.copyOf(sources);
    }

    /** Editor/preview resolution of an OMUI document against project and packaged sources. */
    public static AssetResolver forDocument(OmuiArchive doc, List<? extends AssetSource> sources) {
        return new AssetResolver(OmuiFormat.DEPENDENCIES, doc.dependencies().entries().stream()
                .map((UiDependency d) -> AssetRow.of(d)).toList(), doc.assets(), Map.of(), sources);
    }

    /** Runtime resolution of an SBUI: follows its resolution table, never the source OMUI's. */
    public static AssetResolver forExport(SbuiArchive sbui, List<? extends AssetSource> sources) {
        return new AssetResolver(SbuiFormat.MANIFEST, sbui.manifest().dependencies().stream()
                .map((SbuiDependency d) -> AssetRow.of(d)).toList(), sbui.source().assets(), sbui.assets(), sources);
    }

    public Set<String> ids() {
        return rows.keySet();
    }

    public AssetRow row(String id) {
        return rows.get(id);
    }

    public Resolution resolveAll() {
        return resolve(rows.keySet());
    }

    /** Resolves {@code ids} in code-point order, so diagnostics come out deterministically. */
    public Resolution resolve(Collection<String> ids) {
        return resolve(ids, false);
    }

    /** {@code id} itself, without fallbacks. Errors and drift go to {@code d}. */
    public ResolvedAsset resolveOne(String id, UiDiagnostics d) {
        return resolve(id, true, d);
    }

    /**
     * {@code id}, or for a missing optional row the first fallback in its chain that resolves
     * (the returned asset's {@link ResolvedAsset#id()} then names the fallback). Errors, drift
     * and every fallback taken go to {@code d}. This is what runtimes use; {@link #resolveOne}
     * is the strict single-row lookup.
     */
    public ResolvedAsset resolveWithFallback(String id, UiDiagnostics d) {
        return resolve(id, false, d);
    }

    /**
     * Every shared source that holds {@code id}, in precedence order. More than one with
     * different bytes means a lower source is shadowed; export reports flag it.
     */
    public List<ResolvedAsset> candidates(String id) {
        NativeSources host = NativeSources.hashes(sources);
        List<Found> all = host.ask(FOUND_LIST, "asset_candidates", tableFor(List.of(id)), host.wire(), id);
        return all.stream().map(f -> f.asset(this, host)).toList();
    }

    private record Found(String id, Kind kind, String sha256, AssetOrigin origin, String source, String location) {
        ResolvedAsset asset(AssetResolver from, NativeSources host) {
            UiBytes bytes = switch (origin) {
                case DOCUMENT -> from.document.get(location);
                case EXPORT -> from.exported.get(location);
                default -> host.bytes(sha256);
            };
            return new ResolvedAsset(id, kind, bytes, origin, source, location);
        }
    }

    private record Answer(Map<String, Found> assets, List<UiDiagnostic> diagnostics) {
    }

    private ResolvedAsset resolve(String id, boolean strict, UiDiagnostics d) {
        Resolution r = resolve(List.of(id), strict);
        d.addAll(r.diagnostics());
        return r.get(id);
    }

    private Resolution resolve(Collection<String> ids, boolean strict) {
        NativeSources host = NativeSources.hashes(sources);
        Answer a = host.ask(Answer.class, "asset_resolve", tableFor(ids), host.wire(), ids, strict);
        Map<String, ResolvedAsset> assets = new HashMap<>();
        a.assets().forEach((id, f) -> assets.put(id, f.asset(this, host)));
        return Resolution.of(ids, assets, a.diagnostics());
    }

    /** The rows that resolving {@code ids} can come to, with the hashes of what the archives hold for them. */
    private Object tableFor(Collection<String> ids) {
        Map<String, AssetRow> needed = new LinkedHashMap<>();
        Map<String, String> inDocument = new HashMap<>();
        Map<String, String> inExport = new HashMap<>();
        for (String id : ids) {
            for (AssetRow r = rows.get(id); r != null && needed.putIfAbsent(r.id(), r) == null; r = rows.get(r.fallback())) {
                if (!r.shared() && r.entry() != null) {
                    boolean export = r.placement() == AssetRow.Placement.EXPORT;
                    UiBytes bytes = (export ? exported : document).get(r.entry());
                    if (bytes != null) {
                        (export ? inExport : inDocument).put(r.entry(), bytes.sha256());
                    }
                }
            }
        }
        return Map.of("table", table, "rows", needed.values(), "document", inDocument, "exported", inExport);
    }
}
