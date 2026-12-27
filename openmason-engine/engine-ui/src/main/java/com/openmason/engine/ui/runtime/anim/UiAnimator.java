package com.openmason.engine.ui.runtime.anim;

import com.openmason.engine.format.omui.UiAnimationClip;
import com.openmason.engine.format.omui.UiAnimationClip.LoopMode;
import com.openmason.engine.format.omui.UiBezier;
import com.openmason.engine.format.omui.UiEasing;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.WireEnum;
import com.openmason.engine.format.omui.io.AnimationCodec;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.Wire;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Starts and controls animations from code; documents and scripts have their own ways. The sampler is native
 * (docs/ui-program/ui-animation.md). An owner is any object whose animations are ended together, or null.
 */
public final class UiAnimator {

    /** What an animation leaves behind when it ends on its own. */
    public enum Fill implements WireEnum {
        /** Keep showing the final values until released (the default). */
        HOLD("hold"),
        /** Hand the channels back to the cascade (through declared transitions). */
        RELEASE("release");

        private final String wire;

        Fill(String wire) {
            this.wire = wire;
        }

        @Override
        public String wire() {
            return wire;
        }
    }

    /** How {@link #stop} leaves the channels. */
    public enum StopMode implements WireEnum {
        /** Freeze on the value shown now. */
        HOLD("hold"),
        /** Jump to the final values and hold them (loops hold the current frame). */
        END("end"),
        /** Hand the channels back to the cascade. */
        RELEASE("release");

        private final String wire;

        StopMode(String wire) {
            this.wire = wire;
        }

        @Override
        public String wire() {
            return wire;
        }
    }

    /**
     * How an animation's values combine with what the channel shows (#301).
     */
    public enum Composite implements WireEnum {
        /** Claim the channel: the newest replacing animation wins (the default). */
        REPLACE("replace"),
        /**
         * Stack a delta on top of whatever the channel shows (cascade, transition or replacing
         * animation), summed with other additive animations in the order they started. Only
         * numbers, lengths and colours; a shake over a slide, a pulse over a fade.
         */
        ADD("add");

        private final String wire;

        Composite(String wire) {
            this.wire = wire;
        }

        @Override
        public String wire() {
            return wire;
        }
    }

    /** Receives completions and clip events; called from {@link #sample}, {@link #play} or {@link #stop}. */
    public interface Listener {
        Listener NONE = (token, stopped) -> {
        };

        void finished(long token, boolean stopped);

        default void event(long token, String name) {
        }
    }

    /**
     * @param clock   time source ({@link UiClocks#UI} by default)
     * @param speed   playback rate; 0 pauses
     * @param loop    overrides the clip's mode when non-null
     * @param blend   seconds to cross-fade from what each channel shows
     * @param fill    what the end leaves
     * @param at      clip time to start from
     * @param restart false: a running playback of the same clip by the same owner keeps going
     * @param composite REPLACE (default) or ADD: the clip's key values are deltas stacked on what is shown
     */
    public record PlayOptions(String clock, double speed, LoopMode loop, double blend, Fill fill, double at,
                              boolean restart, Composite composite) {
        public static final PlayOptions DEFAULTS = new PlayOptions(UiClocks.UI, 1, null, 0, Fill.HOLD, 0, true);

        public PlayOptions(String clock, double speed, LoopMode loop, double blend, Fill fill, double at,
                           boolean restart) {
            this(clock, speed, loop, blend, fill, at, restart, Composite.REPLACE);
        }

        public PlayOptions {
            clock = clock == null ? UiClocks.UI : clock;
            fill = fill == null ? Fill.HOLD : fill;
            composite = composite == null ? Composite.REPLACE : composite;
            if (!(speed >= 0) || !Double.isFinite(speed)) {
                throw new IllegalArgumentException("speed must be a finite number >= 0");
            }
            blend = Math.max(0, blend);
            at = Math.max(0, at);
        }

        public PlayOptions withLoop(LoopMode l) {
            return new PlayOptions(clock, speed, l, blend, fill, at, restart, composite);
        }

        public PlayOptions withBlend(double b) {
            return new PlayOptions(clock, speed, loop, b, fill, at, restart, composite);
        }

        public PlayOptions withComposite(Composite c) {
            return new PlayOptions(clock, speed, loop, blend, fill, at, restart, c);
        }
    }

    /**
     * @param from      start values by property (else what each channel shows; the zero delta for ADD)
     * @param bezier    a custom timing curve overriding the tween's easing, or null
     * @param composite REPLACE (default) or ADD: targets are deltas stacked on what is shown
     */
    public record TweenOptions(double delay, String clock, Fill fill, Map<String, UiValue> from, UiBezier bezier,
                               Composite composite) {
        public static final TweenOptions DEFAULTS = new TweenOptions(0, UiClocks.UI, Fill.HOLD, Map.of());

        public TweenOptions {
            delay = Math.max(0, delay);
            clock = clock == null ? UiClocks.UI : clock;
            fill = fill == null ? Fill.HOLD : fill;
            from = from == null ? Map.of() : Map.copyOf(from);
            composite = composite == null ? Composite.REPLACE : composite;
        }

        public TweenOptions(double delay, String clock, Fill fill, Map<String, UiValue> from, UiBezier bezier) {
            this(delay, clock, fill, from, bezier, Composite.REPLACE);
        }

        public TweenOptions(double delay, String clock, Fill fill, Map<String, UiValue> from) {
            this(delay, clock, fill, from, null);
        }

        public TweenOptions withComposite(Composite c) {
            return new TweenOptions(delay, clock, fill, from, bezier, c);
        }
    }

    private final UiDocumentInstance ui;
    private final Map<Object, UiValue> owners = new HashMap<>();
    private final Map<Long, Listener> listeners = new HashMap<>();
    private long lastListener;

    public UiAnimator(UiDocumentInstance ui) {
        this.ui = ui;
        ui.answer("animation", v -> {
            heard(Wire.items(v));
            return null;
        });
    }

    /** @throws IllegalArgumentException for a target that cannot be animated */
    public long tween(String key, Map<String, UiValue> targets, double duration, UiEasing easing, double delay,
                      Listener listener) {
        return tween(null, key, targets, duration, easing, new TweenOptions(delay, UiClocks.UI, Fill.HOLD, Map.of()),
            listener);
    }

    /** {@code targets}: style properties, or {@code prop:<name>}. Returns the token the other calls take. */
    public long tween(Object owner, String key, Map<String, UiValue> targets, double duration, UiEasing easing,
                      TweenOptions options, Listener listener) {
        TweenOptions o = options == null ? TweenOptions.DEFAULTS : options;
        UiBezier b = o.bezier();
        return token(ui.call("tween", owner(owner), UiValue.of(key), new UiValue.Obj(targets), UiValue.of(duration),
            Wire.object("easing", UiValue.of(easing.wire()), "bezier", b == null ? null : Wire.array(UiValue.of(b.x1()),
                UiValue.of(b.y1()), UiValue.of(b.x2()), UiValue.of(b.y2()))),
            Wire.object("delay", UiValue.of(o.delay()), "clock", UiValue.of(o.clock()), "fill",
                UiValue.of(o.fill().wire()), "from", new UiValue.Obj(o.from()), "add",
                UiValue.of(o.composite() == Composite.ADD)), listener(listener)));
    }

    public long play(UiAnimationClip clip, double speed, LoopMode loop, Listener listener) {
        return play(null, clip, new PlayOptions(UiClocks.UI, speed <= 0 ? 1 : speed, loop, 0, Fill.HOLD, 0, true),
            listener);
    }

    /** Plays a clip of the document. Tracks that do not fit are reported and skipped. */
    public long play(Object owner, UiAnimationClip clip, PlayOptions options, Listener listener) {
        PlayOptions o = options == null ? PlayOptions.DEFAULTS : options;
        return token(ui.call("play", owner(owner), clip(clip), UiValue.of(""), Wire.object("clock", UiValue.of(o.clock()), "speed",
            UiValue.of(o.speed()), "loop", o.loop() == null ? null : UiValue.of(o.loop().wire()), "blend",
            UiValue.of(o.blend()), "fill", UiValue.of(o.fill().wire()), "at", UiValue.of(o.at()), "restart",
            UiValue.of(o.restart()), "add", UiValue.of(o.composite() == Composite.ADD)), listener(listener)));
    }

    public boolean stop(long token) {
        return stop(token, StopMode.HOLD);
    }

    /** False once the animation ended; so are {@link #seek} and {@link #setSpeed}. */
    public boolean stop(long token, StopMode mode) {
        return Wire.flag(ui.call("stop", UiValue.of(token), UiValue.of(mode.wire())));
    }

    /** In its own time; events on the way do not fire. */
    public boolean seek(long token, double seconds) {
        return Wire.flag(ui.call("seek", UiValue.of(token), UiValue.of(seconds)));
    }

    public boolean setSpeed(long token, double speed) {
        return Wire.flag(ui.call("set_speed", UiValue.of(token), UiValue.of(speed)));
    }

    /** NaN once it ended. */
    public double elapsed(long token) {
        return Wire.number(ui.call("elapsed", UiValue.of(token)));
    }

    public boolean isRunning(long token) {
        return Wire.flag(ui.call("running", UiValue.of(token)));
    }

    /** Hands one property back to the cascade, through its declared transition. */
    public void release(String key, String property) {
        ui.call("release", UiValue.of(key), UiValue.of(property));
    }

    /** The same for everything {@code owner} wrote, except what the running animation {@code keep} animates. */
    public void releaseHeld(Object owner, long keep) {
        ui.call("release_held", owner(owner), UiValue.of(keep));
    }

    /** Ends {@code owner}'s animations without telling anyone; their values stay. */
    public void clear(Object owner) {
        ui.call("clear_animations", owner(owner));
    }

    public int active() {
        return count(0);
    }

    public int activeTransitions() {
        return count(1);
    }

    public int channelCount() {
        return count(2);
    }

    private int count(int i) {
        return Wire.whole(Wire.item(ui.call("animations"), i));
    }

    private UiValue owner(Object owner) {
        return owner == null ? UiValue.of(0) : owners.computeIfAbsent(owner, o -> ui.call("new_owner"));
    }

    UiValue listener(Listener l) {
        if (l == null || l == Listener.NONE) {
            return UiValue.of(0);
        }
        listeners.put(++lastListener, l);
        return UiValue.of(lastListener);
    }

    private void heard(List<UiValue> v) {
        long id = token(v.get(0));
        Listener l = listeners.get(id);
        String signal = Wire.text(v.get(2));
        if ("event".equals(signal)) {
            l.event(token(v.get(1)), Wire.text(v.get(3)));
        } else {
            listeners.remove(id);
            l.finished(token(v.get(1)), "stopped".equals(signal));
        }
    }

    private static UiValue clip(UiAnimationClip c) {
        return new UiValue.Obj(with(AnimationCodec.write(c).fields(), "id", UiValue.of(c.id())));
    }

    private static Map<String, UiValue> with(Map<String, UiValue> fields, String name, UiValue value) {
        Map<String, UiValue> out = new HashMap<>(fields);
        out.put(name, value);
        return out;
    }

    private static long token(UiValue v) {
        return (long) Wire.number(v);
    }
}
