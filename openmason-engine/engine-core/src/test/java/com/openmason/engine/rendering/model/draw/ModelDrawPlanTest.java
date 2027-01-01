package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.rig.CendaRig;
import com.openmason.engine.testing.ModelInCode;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotSame;
import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The binding of draw plans; what a plan holds is ctest {@code model_draw}'s. */
class ModelDrawPlanTest {

    @BeforeEach
    void library() {
        assumeTrue(CendaRig.isAvailable(), CendaRig.unavailableReason());
    }

    private static ModelInCode squares() {
        return new ModelInCode().part("skin").square(5, -1, 0, 0.5f).group("covered_shirt", 0, 1, 2, 3)
            .part("face").square(2, 1, 0, 0.5f).color(5, 1, 0, 0);
    }

    @Test
    void aLoadedModelsPlan() {
        ModelDrawPlan plan = ModelDrawPlan.of(squares().load());
        assertEquals(2, plan.partCount());
        assertArrayEquals(new int[]{5}, plan.materials(), "the other one has no look");
        assertArrayEquals(new int[]{0, 12}, plan.depthRanges(null));
        assertArrayEquals(new int[]{6, 6}, plan.depthRanges(new ModelAppearance().setVisible(new long[]{2})));
    }

    @Test
    void hiddenGroupsAreWorkedOutOncePerChoice() {
        ModelDrawPlan plan = ModelDrawPlan.of(squares().load());
        assertSame(plan, plan.forAppearance(null));
        assertSame(plan, plan.forAppearance(new ModelAppearance()));
        ModelDrawPlan covered = plan.forAppearance(new ModelAppearance().setHiddenGroups(List.of("covered_shirt")));
        assertNotSame(plan, covered);
        assertSame(covered, plan.forAppearance(new ModelAppearance().setHiddenGroups(List.of("covered_shirt"))));
        assertArrayEquals(new int[]{6, 6}, covered.depthRanges(null));
        assertArrayEquals(new int[]{0, 6}, plan.depthRanges(new ModelAppearance().setKeptGroups(List.of("covered_shirt"))));
        assertArrayEquals(new int[]{0, 12},
            plan.depthRanges(new ModelAppearance().setHiddenGroups(List.of("a group it does not have"))));
    }

    @Test
    void aModelWithoutGroupsIgnoresThem() {
        ModelDrawPlan plan = ModelDrawPlan.of(new ModelInCode().part("p").square(0, 0, 0, 1).load());
        ModelAppearance shirt = new ModelAppearance().setHiddenGroups(List.of("covered_shirt"));
        assertSame(plan, plan.forAppearance(shirt));
        assertSame(shirt.groupMask(), shirt.setHiddenGroups(List.of("covered_shirt")).groupMask(), "the same groups, the same key");
        assertNotSame(shirt.groupMask(), shirt.setHiddenGroups(List.of("face")).groupMask());
    }

    @Test
    void aPlanForIndicesMadeInCode() {
        ModelDrawPlan plan = ModelDrawPlan.whole(36);
        assertEquals(1, plan.partCount());
        assertArrayEquals(new int[]{0}, plan.materials());
        assertArrayEquals(new int[]{0, 36}, plan.depthRanges(null));
    }
}
