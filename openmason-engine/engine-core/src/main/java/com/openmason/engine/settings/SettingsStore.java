package com.openmason.engine.settings;

import com.fasterxml.jackson.core.JsonProcessingException;
import com.fasterxml.jackson.core.type.TypeReference;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.cenda.NativeApi;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.ref.Cleaner;
import java.nio.charset.StandardCharsets;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CopyOnWriteArrayList;

/**
 * A host's settings: typed values with defaults, ranges and choices, one JSON file, and listeners for what changes. The
 * FFM binding of the native store ({@code mason/settings.h}, {@code mst_*}), which holds the values, applies the rules and
 * reads and writes the file; there is no Java fallback.
 *
 * <p>The host {@linkplain #add declares} its settings, keeps the {@link Setting}s it gets and reads them. Safe for use
 * from any thread; listeners run on the thread that made the change, once the whole change (a whole file) is in place.
 */
public final class SettingsStore {

    private static final Logger LOGGER = LoggerFactory.getLogger(SettingsStore.class);

    /** Must equal {@code MST_ABI_VERSION} in settings.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    private static final int CHANGED = 1, ADJUSTED = 2;
    private static final int ERR_VALUE = -2, ERR_MISSING = -3, ERR_IO = -4, ERR_DATA = -5;
    private static final long SETTING_BYTES = 72;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final NativeApi API = NativeApi.open("Mason settings", "mst_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mst_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle CREATE = API.function("mst_create", FunctionDescriptor.of(ADDR));
    private static final MethodHandle DESTROY = API.function("mst_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle ADD = API.function("mst_add", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle NUMBER = API.function("mst_number", FunctionDescriptor.of(F64, ADDR, I32));
    private static final MethodHandle TEXT = API.function("mst_text", FunctionDescriptor.of(ADDR, ADDR, I32));
    private static final MethodHandle SET_NUMBER = API.function("mst_set_number",
        FunctionDescriptor.of(I32, ADDR, I32, F64));
    private static final MethodHandle SET_TEXT = API.function("mst_set_text", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
    private static final MethodHandle RESET = API.function("mst_reset", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle CHECK_NUMBER = API.function("mst_check_number",
        FunctionDescriptor.of(I32, ADDR, I32, F64));
    private static final MethodHandle CHECK_TEXT = API.function("mst_check_text",
        FunctionDescriptor.of(I32, ADDR, I32, ADDR));
    private static final MethodHandle REVISION = API.function("mst_revision", FunctionDescriptor.of(I64, ADDR));
    private static final MethodHandle CHANGES = API.function("mst_changed",
        FunctionDescriptor.of(I32, ADDR, I64, ADDR, I32));
    private static final MethodHandle READ = API.function("mst_read", FunctionDescriptor.of(I32, ADDR, ADDR, I64));
    private static final MethodHandle LOAD = API.function("mst_load", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle PROBLEMS = API.function("mst_problems", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle WRITE = API.function("mst_write", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle SAVE = API.function("mst_save", FunctionDescriptor.of(I32, ADDR, ADDR));

    private static final Cleaner CLEANER = Cleaner.create();
    private static final ObjectMapper JSON = new ObjectMapper();
    private static final TypeReference<LinkedHashMap<String, List<String>>> LISTS = new TypeReference<>() {
    };

    /** Frees the native store with this object. */
    private record Destroy(MemorySegment store) implements Runnable {
        @Override
        public void run() {
            try {
                DESTROY.invokeExact(store);
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }
    }

    /** Guarded by {@code this}, as is every native call on it. */
    private final MemorySegment store;
    private final List<Setting<?>> settings = new ArrayList<>();
    private final Map<String, Setting<?>> byName = new LinkedHashMap<>();
    private final List<Runnable> saveListeners = new CopyOnWriteArrayList<>();

    /** @throws IllegalStateException when the engine's native library is unavailable */
    public SettingsStore() {
        API.require();
        try {
            store = (MemorySegment) CREATE.invokeExact();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (store.equals(MemorySegment.NULL)) throw new OutOfMemoryError("settings store");
        CLEANER.register(this, new Destroy(store));
    }

    public static boolean isAvailable() {
        return API.available();
    }

    /** Why {@link #isAvailable()} is false, or null. */
    public static String unavailableReason() {
        return API.failure();
    }

    /**
     * Declares a setting; the file lists them in this order.
     *
     * @throws IllegalArgumentException for a name already taken or a default that breaks the setting's own rule
     */
    public synchronized <T> Setting<T> add(SettingSpec<T> spec) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment d = arena.allocate(SETTING_BYTES, 8);
            d.set(ADDR, 0, arena.allocateFrom(spec.name()));
            d.set(I32, 8, spec.type().ordinal());
            d.set(I32, 12, spec.flags());
            d.set(F64, 16, spec.min());
            d.set(F64, 24, spec.max());
            d.set(F64, 32, spec.step());
            if (isText(spec)) {
                d.set(ADDR, 48, arena.allocateFrom(text(spec, spec.initial())));
            } else {
                d.set(F64, 40, number(spec.initial()));
            }
            List<String> choices = spec.choices();
            if (!choices.isEmpty()) {
                MemorySegment texts = arena.allocate(ADDR, choices.size());
                for (int i = 0; i < choices.size(); i++) texts.setAtIndex(ADDR, i, arena.allocateFrom(choices.get(i)));
                d.set(ADDR, 56, texts);
                d.set(I32, 64, choices.size());
            }
            int index = (int) ADD.invokeExact(store, d);
            if (index < 0) throw new IllegalArgumentException(lastError());
            Setting<T> setting = new Setting<>(this, spec, index);
            settings.add(setting);
            byName.put(spec.name(), setting);
            return setting;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The setting called {@code name}, or null. */
    public synchronized Setting<?> setting(String name) {
        return byName.get(name);
    }

    /**
     * Reads the file. Values that are wrong or out of range are logged; the rest of the file still counts.
     *
     * @return false when there is no such file
     * @throws IOException when it cannot be read or is not a JSON object; nothing has changed then
     */
    public boolean load(Path file) throws IOException {
        int result = read(arena -> (int) LOAD.invokeExact(store, arena.allocateFrom(file.toAbsolutePath().toString())),
            file.toString());
        return result != ERR_MISSING;
    }

    /** {@link #load} from JSON text. */
    public void loadJson(String json) throws IOException {
        byte[] utf8 = json.getBytes(StandardCharsets.UTF_8);
        read(arena -> (int) READ.invokeExact(store, arena.allocateFrom(ValueLayout.JAVA_BYTE, utf8), (long) utf8.length),
            "settings");
    }

    /**
     * Writes the file, replacing it only once the new one is complete, then calls the save listeners.
     *
     * @throws IOException when it cannot be written; the listeners are called all the same
     */
    public void save(Path file) throws IOException {
        String failure = null;
        synchronized (this) {
            try (Arena arena = Arena.ofConfined()) {
                int result = (int) SAVE.invokeExact(store, arena.allocateFrom(file.toAbsolutePath().toString()));
                if (result < 0) failure = file + ": " + lastError();
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }
        for (Runnable listener : saveListeners) listener.run();
        if (failure != null) throw new IOException(failure);
    }

    /** What {@link #save} writes. */
    public synchronized String toJson() {
        try {
            String json = NativeApi.text((MemorySegment) WRITE.invokeExact(store));
            if (json == null) throw new OutOfMemoryError("settings");
            return json;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Calls {@code listener} after every {@link #save}, on the thread that saved. */
    public void onSave(Runnable listener) {
        saveListeners.add(listener);
    }

    // ── What Setting asks ──────────────────────────────────────────────────────

    <T> boolean set(Setting<T> setting, T value) {
        synchronized (this) {
            int result;
            try (Arena arena = Arena.ofConfined()) {
                result = isText(setting.spec())
                    ? (int) SET_TEXT.invokeExact(store, setting.index, arena.allocateFrom(text(setting.spec(), value)))
                    : (int) SET_NUMBER.invokeExact(store, setting.index, number(value));
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
            if (result < 0) {
                String why = lastError();
                if (result != ERR_VALUE) throw new IllegalStateException(setting.name() + ": " + why);
                LOGGER.warn("Setting '{}' {}; {} ignored", setting.name(), why, value);
                return false;
            }
            if ((result & CHANGED) != 0) setting.refresh();
            if ((result & ADJUSTED) != 0 && !setting.spec().choices().isEmpty()
                && !setting.get().toString().equalsIgnoreCase(String.valueOf(value))) {
                LOGGER.warn("Setting '{}' has no choice '{}'; using '{}'", setting.name(), value, setting.get());
            }
            if ((result & CHANGED) == 0) return false;
        }
        setting.changed();
        return true;
    }

    boolean reset(Setting<?> setting) {
        synchronized (this) {
            try {
                if (((int) RESET.invokeExact(store, setting.index) & CHANGED) == 0) return false;
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
            setting.refresh();
        }
        setting.changed();
        return true;
    }

    synchronized <T> String problem(Setting<T> setting, T value) {
        try (Arena arena = Arena.ofConfined()) {
            int result = isText(setting.spec())
                ? (int) CHECK_TEXT.invokeExact(store, setting.index, arena.allocateFrom(text(setting.spec(), value)))
                : (int) CHECK_NUMBER.invokeExact(store, setting.index, number(value));
            return result < 0 ? lastError() : null;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The native value of a setting, as the Java type of its spec. */
    synchronized Object read(SettingSpec<?> spec, int index) {
        try {
            if (isText(spec)) {
                String text = NativeApi.text((MemorySegment) TEXT.invokeExact(store, index));
                if (spec.type() == SettingSpec.Type.LISTS) return lists(text);
                return text.isEmpty() && (spec.flags() & SettingSpec.OPTIONAL) != 0 ? null : text;
            }
            double number = (double) NUMBER.invokeExact(store, index);
            return switch (spec.type()) {
                case BOOL -> number != 0;
                case INT -> (int) number;
                default -> (float) number;
            };
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ── Marshalling ────────────────────────────────────────────────────────────

    @FunctionalInterface
    private interface Reading {
        int run(Arena arena) throws Throwable;
    }

    private int read(Reading reading, String what) throws IOException {
        List<Setting<?>> changed = new ArrayList<>();
        int result;
        synchronized (this) {
            try (Arena arena = Arena.ofConfined()) {
                long before = (long) REVISION.invokeExact(store);
                result = reading.run(arena);
                if (result == ERR_IO || result == ERR_DATA) throw new IOException(what + ": " + lastError());
                if (result < 0 && result != ERR_MISSING) throw new IllegalStateException(what + ": " + lastError());
                if (result > 0) {
                    NativeApi.text((MemorySegment) PROBLEMS.invokeExact(store)).lines()
                        .forEach(line -> LOGGER.warn("{}: {}", what, line));
                }
                MemorySegment out = arena.allocate(I32, Math.max(1, settings.size()));
                int count = (int) CHANGES.invokeExact(store, before, out, settings.size());
                for (int i = 0; i < count; i++) changed.add(settings.get(out.getAtIndex(I32, i)));
                changed.forEach(Setting::refresh);
            } catch (IOException e) {
                throw e;
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }
        changed.forEach(Setting::changed);
        return result;
    }

    private static boolean isText(SettingSpec<?> spec) {
        return spec.type() == SettingSpec.Type.TEXT || spec.type() == SettingSpec.Type.LISTS;
    }

    private static double number(Object value) {
        return value instanceof Boolean b ? (b ? 1 : 0) : ((Number) value).doubleValue();
    }

    private static String text(SettingSpec<?> spec, Object value) {
        if (value == null) return spec.type() == SettingSpec.Type.LISTS ? "{}" : "";
        if (value instanceof String s) return s;
        try {
            return JSON.writeValueAsString(value);
        } catch (JsonProcessingException e) {
            throw new IllegalArgumentException(e);
        }
    }

    private static Map<String, List<String>> lists(String json) throws JsonProcessingException {
        Map<String, List<String>> read = JSON.readValue(json, LISTS);
        read.replaceAll((name, list) -> List.copyOf(list));
        return Collections.unmodifiableMap(read);
    }

    private static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
