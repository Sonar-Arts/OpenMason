package com.openmason.engine.character;

import com.openmason.engine.abi.AppearanceAbi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.ref.Cleaner;
import java.util.ArrayList;
import java.util.List;

/**
 * A character appearance record ({@code cc_look}, OpenMason #162; Roblox's HumanoidDescription as data): slot
 * name -> value, saved with a player as JSON and replicated as compact binary. Unknown slots and value types
 * survive every round trip; {@link #diff} / {@link #apply} replicate only what changed. Resolve one against a
 * character with {@code cap_*} (#162). Not thread-safe.
 */
public final class Look implements AutoCloseable {

    private static final Cleaner CLEANER = Cleaner.create();

    /** Value types (= {@code CC_LOOK_*}); other values are types this reader does not know. */
    public static final int REMOVE = 0;
    public static final int COLOR = 1;
    public static final int BOOL = 2;
    public static final int STRING = 3;
    public static final int NUMBER = 4;
    public static final int JSON = 5;

    /**
     * One slot. {@code color} (0..1, 8 bits per channel) for {@link #COLOR}, {@code flag} for {@link #BOOL},
     * {@code number} for {@link #NUMBER}, {@code text} for {@link #STRING} / {@link #JSON} (an unknown type's
     * payload as hex).
     */
    public record Slot(String name, int type, float[] color, boolean flag, float number, String text) {}

    /** The look could not be read: corrupt, or ({@link #newerVersion()}) a newer major version. */
    public static final class LookFormatException extends IllegalArgumentException {
        private final boolean newer;

        LookFormatException(String message, boolean newer) {
            super(message);
            this.newer = newer;
        }

        public boolean newerVersion() {
            return newer;
        }
    }

    private static final class State implements Runnable {
        volatile MemorySegment handle;

        State(MemorySegment handle) {
            this.handle = handle;
        }

        @Override
        public void run() {
            MemorySegment h = handle;
            handle = null;
            if (h != null && !h.equals(MemorySegment.NULL)) {
                try {
                    AppearanceAbi.cc_look_destroy(h);
                } catch (Throwable ignored) {
                    // best effort
                }
            }
        }
    }

    private final State state;
    private final Cleaner.Cleanable cleanable;

    private Look(MemorySegment handle) {
        if (handle.equals(MemorySegment.NULL)) throw new IllegalStateException("cc_look: " + CendaCharacter.lastError());
        this.state = new State(handle);
        this.cleanable = CLEANER.register(this, state);
    }

    /** An empty record. */
    public static Look create() {
        CendaCharacter.requireAvailable();
        return new Look(AppearanceAbi.cc_look_create());
    }

    /** Reads either encoding (JSON or binary). */
    public static Look read(byte[] bytes) {
        CendaCharacter.requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment data = arena.allocateFrom(ValueLayout.JAVA_BYTE, bytes);
            MemorySegment rc = arena.allocate(4, 4);
            MemorySegment h = AppearanceAbi.cc_look_read(data, (long) bytes.length, rc);
            if (h.equals(MemorySegment.NULL)) {
                int code = rc.get(ValueLayout.JAVA_INT, 0);
                throw new LookFormatException(CendaCharacter.lastError(), code == -4);
            }
            return new Look(h);
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaCharacter.rethrow(t);
        }
    }

    MemorySegment handle() {
        MemorySegment h = state.handle;
        if (h == null) throw new IllegalStateException("look closed");
        return h;
    }

    public Look copy() {
        return new Look(AppearanceAbi.cc_look_clone(handle()));
    }

    /** The JSON encoding (saves, tools). */
    public byte[] writeJson() {
        byte[] b = CendaAppearance.take(AppearanceAbi.cc_look_write_json(handle()));
        if (b == null) throw new IllegalStateException("cc_look_write_json: " + CendaCharacter.lastError());
        return b;
    }

    /** The binary encoding (network). */
    public byte[] writeBinary() {
        byte[] b = CendaAppearance.take(AppearanceAbi.cc_look_write_binary(handle()));
        if (b == null) throw new IllegalStateException("cc_look_write_binary: " + CendaCharacter.lastError());
        return b;
    }

    /** The character's object id the record is for ("" = any). */
    public String character() {
        return CendaCharacter.string(AppearanceAbi.cc_look_character(handle()));
    }

    public Look setCharacter(String objectId) {
        try (Arena arena = Arena.ofConfined()) {
            CendaAppearance.check(AppearanceAbi.cc_look_set_character(handle(),
                arena.allocateFrom(objectId == null ? "" : objectId)), "setCharacter");
            return this;
        }
    }

    public int count() {
        return AppearanceAbi.cc_look_count(handle());
    }

    /** The slot named {@code name}, or null. */
    public Slot get(String name) {
        try (Arena arena = Arena.ofConfined()) {
            int i = AppearanceAbi.cc_look_find(handle(), arena.allocateFrom(name));
            return i < 0 ? null : slot(i);
        }
    }

    /** Every slot in record order. */
    public List<Slot> slots() {
        int n = count();
        List<Slot> out = new ArrayList<>(n);
        for (int i = 0; i < n; i++) out.add(slot(i));
        return out;
    }

    private Slot slot(int index) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment name = arena.allocate(ValueLayout.ADDRESS), type = arena.allocate(4, 4),
                color = arena.allocate(12, 4), flag = arena.allocate(4, 4), number = arena.allocate(4, 4),
                text = arena.allocate(ValueLayout.ADDRESS);
            CendaAppearance.check(AppearanceAbi.cc_look_get(handle(), index, name, type, color, flag,
                number, text), "slot");
            return new Slot(CendaCharacter.string(name.get(ValueLayout.ADDRESS, 0)), type.get(ValueLayout.JAVA_INT, 0),
                color.toArray(ValueLayout.JAVA_FLOAT), flag.get(ValueLayout.JAVA_INT, 0) != 0,
                number.get(ValueLayout.JAVA_FLOAT, 0), CendaCharacter.string(text.get(ValueLayout.ADDRESS, 0)));
        }
    }

    /** A colour (0..1 per channel; stored with 8 bits each). */
    public Look setColor(String name, float r, float g, float b) {
        try (Arena arena = Arena.ofConfined()) {
            CendaAppearance.check(AppearanceAbi.cc_look_set_color(handle(), arena.allocateFrom(name),
                arena.allocateFrom(ValueLayout.JAVA_FLOAT, r, g, b)), "setColor");
            return this;
        }
    }

    public Look setBool(String name, boolean value) {
        try (Arena arena = Arena.ofConfined()) {
            CendaAppearance.check(AppearanceAbi.cc_look_set_bool(handle(), arena.allocateFrom(name),
                value ? 1 : 0), "setBool");
            return this;
        }
    }

    /** A string (a body name, an item id; "" = empty). "#rrggbb" is refused: that is a colour. */
    public Look setString(String name, String value) {
        try (Arena arena = Arena.ofConfined()) {
            CendaAppearance.check(AppearanceAbi.cc_look_set_string(handle(), arena.allocateFrom(name),
                arena.allocateFrom(value)), "setString");
            return this;
        }
    }

    public Look setNumber(String name, float value) {
        try (Arena arena = Arena.ofConfined()) {
            CendaAppearance.check(AppearanceAbi.cc_look_set_number(handle(), arena.allocateFrom(name),
                value), "setNumber");
            return this;
        }
    }

    /** A JSON object or array, kept verbatim (minified). */
    public Look setJson(String name, String json) {
        try (Arena arena = Arena.ofConfined()) {
            CendaAppearance.check(AppearanceAbi.cc_look_set_json(handle(), arena.allocateFrom(name),
                arena.allocateFrom(json)), "setJson");
            return this;
        }
    }

    public Look remove(String name) {
        try (Arena arena = Arena.ofConfined()) {
            CendaAppearance.check(AppearanceAbi.cc_look_remove(handle(), arena.allocateFrom(name)),
                "remove");
            return this;
        }
    }

    /** Same character and slots with the same values (order ignored). */
    public boolean sameAs(Look other) {
        return AppearanceAbi.cc_look_equal(handle(), other.handle()) == 1;
    }

    /** A patch turning this record into {@code to} (changed slots, removals, the character if it changed). */
    public Look diff(Look to) {
        return new Look(AppearanceAbi.cc_look_diff(handle(), to.handle()));
    }

    /** Applies a patch (or overwrites with any record's slots). */
    public Look apply(Look patch) {
        CendaAppearance.check(AppearanceAbi.cc_look_apply(handle(), patch.handle()), "apply");
        return this;
    }

    @Override
    public void close() {
        cleanable.clean();
    }
}
