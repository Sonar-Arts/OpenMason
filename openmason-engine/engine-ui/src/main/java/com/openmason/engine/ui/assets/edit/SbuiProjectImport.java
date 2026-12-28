package com.openmason.engine.ui.assets.edit;

import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.sbui.SbuiArchive;
import com.openmason.engine.format.sbui.SbuiImporter;
import com.openmason.engine.ui.assets.NativeSources;
import com.openmason.engine.ui.assets.ProjectAssetSource;

import java.util.Map;

/**
 * Imports an SBUI into a project, turning the assets the export collected into shared project
 * assets. Per collected dependency:
 * <ul>
 *   <li>the project has nothing under that id → the bytes are written (hint path, else
 *       convention path);</li>
 *   <li>the project has identical bytes → reused, nothing written;</li>
 *   <li>the project has different bytes → the imported copy gets a fresh id
 *       ({@code <id>-imported}, {@code <id>-imported-2}, ...) and every reference in the
 *       document is remapped. Existing project assets are never overwritten.</li>
 * </ul>
 * For a document that should stay self-contained instead, use
 * {@link SbuiImporter#importPortable}.
 */
public final class SbuiProjectImport {

    /**
     * @param edit     the imported document and the project writes ({@link AssetEdit#apply})
     * @param remapped original id → id the imported copy was given
     */
    public record Result(AssetEdit edit, Map<String, String> remapped) {
    }

    private SbuiProjectImport() {
    }

    private record Answer(EditAnswer edit, Map<String, String> remapped) {
    }

    public static Result importIntoProject(SbuiArchive sbui, ProjectAssetSource project) throws UiFormatException {
        Answer a = NativeAuthor.call(Answer.class, "asset_import", sbui, NativeSources.project(project));
        return new Result(a.edit().edit(a.edit().before()), a.remapped());
    }
}
