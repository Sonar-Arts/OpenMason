package com.openmason.main.systems.uiEditor;

import org.junit.jupiter.api.Test;

/** The edits of {@code *.steps} make in this editor what the files say ({@link UiDocFixtures}); ctest {@code editor_uidoc_replay}. */
class UiDocStepsFixtureTest {

    @Test
    void theDocumentsAreWhatThisEditorMakes() throws Exception {
        // Copied keys are shared by all documents of a program: begin without those of another test.
        var copied = com.openmason.main.systems.uiEditor.timeline.TimelineSession.class.getDeclaredField("clipboard");
        copied.setAccessible(true);
        copied.set(null, java.util.List.of());
        UiDocFixtures.answerAll(".steps", UiDocSteps::new);
    }
}
