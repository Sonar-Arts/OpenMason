package com.openmason.engine.ui.script;

import com.openmason.engine.format.omui.io.NativeAuthor;

import java.util.List;
import java.util.Set;
import java.util.stream.Collectors;

/**
 * The {@code ui} API surface (#292) as authors see it: completion and the LuaLS stubs ({@link UiApiStubs}) read it. The
 * table is native (native/ui_author/src/script_check.cpp), beside the check that uses it.
 *
 * <p>Owners: {@code ui} (module functions), {@code ui.Element}, {@code ui.Canvas},
 * {@code ui.Handle}, {@code ui.Event}, and {@code module} (lifecycle hooks a code-behind defines).
 */
public final class UiApiCatalog {

    /**
     * @param owner   {@code ui}, {@code ui.Element}, {@code ui.Canvas}, {@code ui.Handle},
     *                {@code ui.Event} or {@code module}
     * @param params  LuaLS parameters, {@code name type} pairs separated by commas ({@code ?} = optional)
     * @param returns LuaLS return type(s), empty for none
     */
    public record Member(String owner, String name, String params, String returns, String doc, boolean field) {
    }

    private record Api(int version, List<Member> members) {
    }

    private static final Api API = NativeAuthor.ask(Api.class, "script_api");

    /** The {@code uiApi} a document targets; equals {@code OmuiFormat.UI_API_VERSION}. */
    public static final int VERSION = API.version();
    public static final List<Member> MEMBERS = List.copyOf(API.members());

    private UiApiCatalog() {
    }

    public static List<Member> of(String owner) {
        return MEMBERS.stream().filter(m -> m.owner().equals(owner)).toList();
    }

    public static Set<String> hookNames() {
        return of("module").stream().map(Member::name).collect(Collectors.toUnmodifiableSet());
    }
}
