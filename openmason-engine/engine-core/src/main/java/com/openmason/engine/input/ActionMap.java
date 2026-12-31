package com.openmason.engine.input;

import com.openmason.engine.abi.InputAbi;
import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.function.Function;
import java.util.stream.IntStream;

import static com.openmason.engine.input.MasonInput.ADDR;
import static com.openmason.engine.input.MasonInput.I32;

/**
 * Bindings from keys and controller buttons to a host's own actions: the binding of {@code mip_map} ({@code mason/input.h}), which
 * holds the rules and the wire form. Never changes: {@link #withKeys} and {@link #withButtons} return a copy.
 *
 * @param <A> the host's action type (an enum, usually)
 */
public final class ActionMap<A> {

    /** A host's actions in the order they are matched, each with a stable wire id ({@code "ui.submit"}). */
    public static final class ActionSet<A> {
        private final List<A> actions;
        private final List<String> ids;
        private final Map<A, Integer> index = new LinkedHashMap<>();

        private ActionSet(List<A> actions, Function<A, String> id) {
            this.actions = List.copyOf(actions);
            ids = this.actions.stream().map(id).toList();
            for (A a : this.actions) index.put(a, index.size());
        }

        public static <A> ActionSet<A> of(List<A> actions, Function<A, String> id) {
            return new ActionSet<>(actions, id);
        }

        /** Every constant of {@code type}, in declaration order. */
        public static <E extends Enum<E>> ActionSet<E> ofEnum(Class<E> type, Function<E, String> id) {
            return new ActionSet<>(List.of(type.getEnumConstants()), id);
        }

        int indexOf(A action) {
            Integer i = index.get(action);
            if (i == null) throw new IllegalArgumentException("not in this map's action set: " + action);
            return i;
        }

        private A at(int i) {
            return i < 0 ? null : actions.get(i);
        }
    }

    final ActionSet<A> set;
    final MemorySegment map;

    private ActionMap(ActionSet<A> set, MemorySegment map) {
        this.set = set;
        this.map = MasonInput.owned(this, map, InputAbi::mip_map_destroy);
    }

    /** A map of {@code set} with nothing bound. */
    public static <A> ActionMap<A> empty(ActionSet<A> set) {
        MasonInput.API.require();
        int count = set.ids.size();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment ids = arena.allocate(ADDR, count);
            for (int i = 0; i < count; i++) ids.setAtIndex(ADDR, i, arena.allocateFrom(set.ids.get(i)));
            return new ActionMap<>(set, InputAbi.mip_map_create(ids, count));
        }
    }

    private ActionMap<A> copy() {
        return new ActionMap<>(set, InputAbi.mip_map_copy(map));
    }

    /** The action {@code key} with {@code modifiers} triggers, or null. */
    public A actionForKey(int key, int modifiers) {
        return set.at(InputAbi.mip_map_for_key(map, key, modifiers));
    }

    /** The action a controller button triggers, or null. */
    public A actionForButton(int button) {
        return set.at(InputAbi.mip_map_for_button(map, button));
    }

    public List<KeyChord> keys(A action) {
        int at = set.indexOf(action);
        try (Arena arena = Arena.ofConfined()) {
            int count = InputAbi.mip_map_keys(map, at, MemorySegment.NULL, 0);
            MemorySegment out = arena.allocate(I32, 2L * count);
            int written = InputAbi.mip_map_keys(map, at, out, count);
            return IntStream.range(0, written).mapToObj(i -> new KeyChord(out.getAtIndex(I32, 2L * i), out.getAtIndex(I32, 2L * i + 1))).toList();
        }
    }

    public List<Integer> buttons(A action) {
        int at = set.indexOf(action);
        try (Arena arena = Arena.ofConfined()) {
            int count = InputAbi.mip_map_buttons(map, at, MemorySegment.NULL, 0);
            MemorySegment out = arena.allocate(I32, count);
            int written = InputAbi.mip_map_buttons(map, at, out, count);
            return IntStream.range(0, written).mapToObj(i -> out.getAtIndex(I32, i)).toList();
        }
    }

    /** A copy with {@code action} bound to exactly {@code chords} (empty unbinds). */
    public ActionMap<A> withKeys(A action, List<KeyChord> chords) {
        int at = set.indexOf(action);
        ActionMap<A> m = copy();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocateFrom(I32, chords.stream().flatMapToInt(c -> IntStream.of(c.key(), c.modifiers())).toArray());
            InputAbi.mip_map_set_keys(m.map, at, in, chords.size());
            return m;
        }
    }

    /** A copy with {@code action} bound to exactly {@code buttons} (empty unbinds). */
    public ActionMap<A> withButtons(A action, List<Integer> buttons) {
        int at = set.indexOf(action);
        ActionMap<A> m = copy();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocateFrom(I32, buttons.stream().mapToInt(Integer::intValue).toArray());
            InputAbi.mip_map_set_buttons(m.map, at, in, buttons.size());
            return m;
        }
    }

    /** {@code action} bound to {@code keyCodes} with any modifiers. */
    public ActionMap<A> withAnyKeys(A action, int... keyCodes) {
        return withKeys(action, Arrays.stream(keyCodes).mapToObj(KeyChord::any).toList());
    }

    /** Every action, bound or not, with its entries ({@code "key:257"}, {@code "key:90+ctrl"}, {@code "pad:0"}). */
    public Map<String, List<String>> toWire() {
        Map<String, List<String>> out = new LinkedHashMap<>();
        for (int i = 0; i < set.ids.size(); i++) {
            out.put(set.ids.get(i), NativeApi.text(InputAbi.mip_map_text(map, i)).lines().toList());
        }
        return out;
    }

    /** {@code defaults} with what {@link #toWire} once said; what makes no sense in it leaves an action as it is. */
    public static <A> ActionMap<A> fromWire(Map<String, List<String>> wire, ActionMap<A> defaults) {
        if (wire == null) return defaults;
        ActionMap<A> m = defaults.copy();
        try (Arena arena = Arena.ofConfined()) {
            for (Map.Entry<String, List<String>> e : wire.entrySet()) {
                if (e.getKey() == null || e.getValue() == null) continue;
                StringBuilder text = new StringBuilder();
                for (String entry : e.getValue()) text.append(entry == null ? "" : entry).append('\n');
                InputAbi.mip_map_read(m.map, arena.allocateFrom(e.getKey()), arena.allocateFrom(text.toString()));
            }
        }
        return m;
    }

    @Override
    public boolean equals(Object o) {
        return o instanceof ActionMap<?> m && m.set.actions.equals(set.actions) && InputAbi.mip_map_equal(map, m.map) != 0;
    }

    @Override
    public int hashCode() {
        return toWire().hashCode();
    }

    @Override
    public String toString() {
        return "ActionMap" + toWire();
    }
}
