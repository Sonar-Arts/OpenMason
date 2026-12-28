package com.openmason.engine.format.omui;

import com.openmason.engine.format.omui.UiManifest.HostRequirement;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * What a host (Stonebreak, or the editor preview with fixtures) provides. Integer versions
 * are cumulative: a host at version N of a contract serves documents targeting 1..N.
 *
 * @param uiApi           newest Lua {@code ui} API the host implements
 * @param layoutSemantics layout semantics ids the host can lay out
 * @param hostApis        host contract id → newest implemented version
 * @param providers       provider id → newest implemented version
 */
public record UiHostProfile(int uiApi, Set<String> layoutSemantics, Map<String, Integer> hostApis,
                            Map<String, Integer> providers) {

    public UiHostProfile {
        layoutSemantics = Set.copyOf(layoutSemantics);
        hostApis = Map.copyOf(hostApis);
        providers = Map.copyOf(providers);
    }

    /**
     * @return diagnostics; any error means the host must refuse the document (the game shows
     * them instead of claiming full portability)
     */
    public List<UiDiagnostic> check(UiRequirements r) {
        return NativeAuthor.ask(WireTypes.DIAGNOSTICS, "host_check", new Needs(r.uiApi(), r.layoutSemantics(),
            r.requires(), r.hostApis(), r.providers()), this);
    }

    /** Requirements as they cross, whatever class they are. */
    private record Needs(int uiApi, String layoutSemantics, List<String> requires, List<HostRequirement> hostApis,
                         List<HostRequirement> providers) {
    }
}
