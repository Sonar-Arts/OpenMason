package com.openmason.engine.ui.diag;

import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.Wire;

import java.util.EnumSet;
import java.util.List;
import java.util.Objects;
import java.util.Set;

/**
 * What an open document costs, against its budgets (#296): Lua time per host frame, Lua heap and layout time. The
 * document measures itself (native {@code ui/src/budgets.hpp}: which budgets, when one is over); this reads it.
 * Attach after the scripts were opened, so that loading them is charged to no frame.
 */
public final class UiFrameMonitor {

    /** Which budgets: a screen, one drawn on every gameplay frame, one with a {@code Canvas}. */
    public enum Kind { MENU, HUD, MINIGAME }

    public enum Metric { SCRIPT_FRAME, SCRIPT_SPIKE, MEMORY, LAYOUT }

    /**
     * Times in milliseconds, those of scripts over the last two seconds or so.
     *
     * @param layoutBudgetMillis for a tree of {@code nodes} elements
     * @param layouts            without the cold ones: the first of a document or a reload
     * @param overrunCount       times a metric went over its budget
     * @param over               metrics over their budget now
     * @param overruns           what to log of those that went over since the last reading
     */
    public record Snapshot(Kind kind, double scriptBudgetMillis, double spikeBudgetMillis, long memoryBudgetBytes,
                           double layoutBudgetMillis, long frames, double scriptLastMillis, double scriptMeanMillis,
                           double scriptMaxMillis, long memoryBytes, long memoryPeakBytes, long layouts,
                           double layoutLastMillis, double layoutMaxMillis, double coldLayoutMillis, int nodes,
                           long overrunCount, Set<Metric> over, List<String> overruns) {

        private static Snapshot read(UiValue v) {
            Set<Metric> over = EnumSet.noneOf(Metric.class);
            Wire.items(Wire.get(v, "over")).forEach(m -> over.add(Metric.valueOf(Wire.text(m))));
            return new Snapshot(Kind.valueOf(Wire.text(Wire.get(v, "kind"))), number(v, "scriptBudget"),
                number(v, "spikeBudget"), (long) number(v, "memoryBudget"), number(v, "layoutBudget"),
                (long) number(v, "frames"), number(v, "scriptLast"), number(v, "scriptMean"), number(v, "scriptMax"),
                (long) number(v, "memory"), (long) number(v, "memoryPeak"), (long) number(v, "layouts"),
                number(v, "layoutLast"), number(v, "layoutMax"), number(v, "layoutCold"), (int) number(v, "nodes"),
                (long) number(v, "overrunCount"), over, Wire.list(Wire.get(v, "overruns"), Wire::text));
        }

        private static double number(UiValue v, String field) {
            return Wire.number(Wire.get(v, field));
        }
    }

    private final UiDocumentInstance ui;

    private UiFrameMonitor(UiDocumentInstance ui) {
        this.ui = Objects.requireNonNull(ui, "ui");
    }

    /** Measures {@code ui} from now on; again changes nothing. */
    public static UiFrameMonitor attach(UiDocumentInstance ui) {
        UiFrameMonitor m = new UiFrameMonitor(ui);
        ui.call("monitor");
        return m;
    }

    /** Whose figures these are. */
    public UiDocumentInstance instance() {
        return ui;
    }

    /** True once its document closed; hosts drop closed monitors from their lists. */
    public boolean isClosed() {
        return ui.isClosed();
    }

    /** The figures now; takes the {@link Snapshot#overruns}. Null once the document closed. */
    public Snapshot snapshot() {
        return isClosed() ? null : Snapshot.read(ui.call("monitor_state"));
    }
}
