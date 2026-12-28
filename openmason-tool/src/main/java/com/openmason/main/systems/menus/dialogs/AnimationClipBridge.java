package com.openmason.main.systems.menus.dialogs;

import java.util.function.BiConsumer;
import java.util.function.Supplier;

/**
 * The SBE/SBO state editors' link to the open animation clip, so a state's
 * embedded clip round-trips without going through a file on disk: "From editor"
 * embeds the clip currently open for the {@code anim_*} tools, "Edit in editor"
 * loads the state's embedded clip into that session. No tab shows it; clips are
 * edited in the C++ editor, so save finished work with {@code anim_save}.
 *
 * @param fromEditor   the anim_* tools' current clip as .omanim bytes (null if unavailable)
 * @param openInEditor opens these bytes in the anim_* tools' session, labelled
 * @param editorClipName name of the clip currently open for the anim_* tools (for labels)
 */
public record AnimationClipBridge(Supplier<byte[]> fromEditor,
                                  BiConsumer<byte[], String> openInEditor,
                                  Supplier<String> editorClipName) {
}
