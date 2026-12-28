package com.openmason.engine.format.omui.io;

import com.openmason.engine.format.omui.SchemaVersion;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.WireEnum;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.lang.reflect.Constructor;
import java.lang.reflect.ParameterizedType;
import java.lang.reflect.RecordComponent;
import java.lang.reflect.Type;
import java.lang.reflect.TypeVariable;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;

/**
 * Values as they cross to native code: a tag byte, then little-endian content (mason/lua_host.h). {@link UiValue}s,
 * numbers, text, {@link UiBytes}, collections, enums by their wire word, and records by the names of their components:
 * null components are left out, and an {@code unknown} map holds the fields the record has no component for. Which
 * defaults, ranges and orders apply is the native side's to know.
 *
 * <p>Encodes into memory it keeps and grows; decoding reads a buffer the native side owns.
 */
public final class WireCodec {

    private static final byte NIL = 0x00;
    private static final byte FALSE = 0x01;
    private static final byte TRUE = 0x02;
    private static final byte NUMBER = 0x03;
    private static final byte INTEGER = 0x04;
    private static final byte STRING = 0x05;
    private static final byte ARRAY = 0x06;
    private static final byte MAP = 0x07;

    private static final int MAX_DEPTH = 1024;
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT_UNALIGNED;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG_UNALIGNED;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE_UNALIGNED;
    private static final ValueLayout.OfByte I8 = ValueLayout.JAVA_BYTE;

    private final Arena arena;
    private MemorySegment segment;
    private long position;

    public WireCodec(Arena arena) {
        this.arena = arena;
        segment = arena.allocate(1 << 12, 8);
    }

    /** What {@code value} is as a {@link UiValue}: a record as the object native code sees. */
    public static UiValue value(Object value) {
        try (Arena a = Arena.ofConfined()) {
            WireCodec c = new WireCodec(a).encode(value);
            return decode(c.segment(), c.length());
        }
    }

    // ── encoding ────────────────────────────────────────────────────────────

    /** Replaces what was encoded before; read it at {@link #segment}, {@link #length} bytes. */
    public WireCodec encode(Object value) {
        position = 0;
        write(value);
        return this;
    }

    public MemorySegment segment() {
        return segment;
    }

    public long length() {
        return position;
    }

    private void write(Object value) {
        switch (value) {
            case null -> tag(NIL);
            case UiValue.Null n -> tag(NIL);
            case UiValue.Bool b -> tag(b.value() ? TRUE : FALSE);
            case UiValue.Num n -> number(n.value());
            case UiValue.Str s -> string(s.value());
            case UiValue.Arr a -> list(a.items());
            case UiValue.Obj o -> map(o.fields());
            case String s -> string(s);
            case Boolean b -> tag(b ? TRUE : FALSE);
            case Number n -> number(n.doubleValue());
            case UiBytes b -> bytes(b.toArray());
            case byte[] b -> bytes(b);
            case WireEnum e -> string(e.wire());
            case Enum<?> e -> string(e.name());
            case SchemaVersion v -> string(v.toString());
            case Collection<?> c -> list(c);
            case Map<?, ?> m -> map(m);
            case Record r -> record(r);
            default -> throw new IllegalArgumentException("no wire form for " + value.getClass());
        }
    }

    private void number(double n) {
        tag(NUMBER);
        ensure(8);
        segment.set(F64, position, n);
        position += 8;
    }

    private void list(Collection<?> items) {
        tag(ARRAY);
        count(items.size());
        items.forEach(this::write);
    }

    private void map(Map<?, ?> fields) {
        tag(MAP);
        count(fields.size());
        fields.forEach((key, value) -> {
            string((String) (key instanceof WireEnum e ? e.wire() : key));
            write(value);
        });
    }

    private void record(Record r) {
        Shape shape = Shape.of(r.getClass());
        Object[] parts = shape.parts(r);
        if (shape.list) {
            list(Arrays.asList(parts));
            return;
        }
        tag(MAP);
        long at = position;
        count(0);
        int n = 0;
        for (int i = 0; i < parts.length; i++) {
            if (i != shape.unknown && parts[i] != null) {
                string(shape.names[i]);
                write(parts[i]);
                n++;
            }
        }
        if (shape.unknown >= 0 && parts[shape.unknown] instanceof Map<?, ?> unknown) {
            for (Map.Entry<?, ?> e : unknown.entrySet()) {
                if (!shape.index.containsKey((String) e.getKey())) { // a component of that name wins
                    string((String) e.getKey());
                    write(e.getValue());
                    n++;
                }
            }
        }
        segment.set(I32, at, n);
    }

    private void tag(byte t) {
        ensure(1);
        segment.set(I8, position++, t);
    }

    private void count(int n) {
        ensure(4);
        segment.set(I32, position, n);
        position += 4;
    }

    /** Unpaired surrogates become {@code ?}. */
    private void string(String s) {
        bytes(s.getBytes(StandardCharsets.UTF_8));
    }

    private void bytes(byte[] b) {
        tag(STRING);
        count(b.length);
        ensure(b.length);
        MemorySegment.copy(b, 0, segment, I8, position, b.length);
        position += b.length;
    }

    private void ensure(long more) {
        if (position + more > segment.byteSize()) {
            MemorySegment larger = arena.allocate(Math.max(position + more, 2 * segment.byteSize()), 8);
            MemorySegment.copy(segment, 0, larger, 0, position);
            segment = larger;
        }
    }

    // ── decoding ────────────────────────────────────────────────────────────

    /** The one value encoded there; {@link UiValue#NULL} for none. */
    public static UiValue decode(MemorySegment bytes, long length) {
        return length == 0 ? UiValue.NULL : new Reader(bytes.reinterpret(length)).value(0);
    }

    /**
     * The value encoded there as a {@code type}: a record, enum, {@link UiBytes}, list, set, map, text, number, or
     * {@link UiValue}. Null (or 0, false) for nil and for what is not there.
     */
    @SuppressWarnings("unchecked")
    public static <T> T decode(MemorySegment bytes, long length, Type type) {
        return (T) (length == 0 ? absent(type) : new Reader(bytes.reinterpret(length)).read(type, 0));
    }

    private static Object absent(Type type) {
        return type == boolean.class ? (Object) false : type == int.class ? (Object) 0 : type == long.class ? (Object) 0L
            : type == double.class ? (Object) 0.0 : null;
    }

    private static final class Reader {
        private final MemorySegment bytes; // bounds-checked: a broken length cannot read past the buffer
        private long at;

        Reader(MemorySegment bytes) {
            this.bytes = bytes;
        }

        UiValue value(int depth) {
            if (depth > MAX_DEPTH) {
                throw new IllegalArgumentException("a native value is nested too deeply");
            }
            byte tag = bytes.get(I8, at++);
            return switch (tag) {
                case NIL -> UiValue.NULL;
                case FALSE -> UiValue.FALSE;
                case TRUE -> UiValue.TRUE;
                case NUMBER, INTEGER -> UiValue.of(number(tag));
                case STRING -> UiValue.of(string());
                case ARRAY -> {
                    int n = count();
                    List<UiValue> items = new ArrayList<>(n);
                    for (int i = 0; i < n; i++) {
                        items.add(value(depth + 1));
                    }
                    yield new UiValue.Arr(items);
                }
                case MAP -> new UiValue.Obj(fields(UiValue.class, depth));
                default -> throw new IllegalArgumentException("not an encoded value: tag " + tag);
            };
        }

        Object read(Type type, int depth) {
            if (type == UiValue.class) {
                return value(depth);
            }
            byte tag = bytes.get(I8, at);
            if (tag == NIL) {
                at++;
                return absent(type);
            }
            if (type instanceof ParameterizedType p) {
                Type[] of = p.getActualTypeArguments();
                at++;
                if (((Class<?>) p.getRawType()).isRecord()) {
                    return record(Shape.of((Class<?>) p.getRawType()), tag, depth, of);
                }
                if (Map.class.isAssignableFrom((Class<?>) p.getRawType())) {
                    expect(tag, MAP, type);
                    return fields(of[1], depth);
                }
                expect(tag, ARRAY, type);
                int n = count();
                Collection<Object> items = p.getRawType() == List.class ? new ArrayList<>(n) : new LinkedHashSet<>();
                for (int i = 0; i < n; i++) {
                    items.add(read(of[0], depth + 1));
                }
                return items;
            }
            Class<?> c = (Class<?>) type;
            at++;
            if (c == boolean.class || c == Boolean.class) {
                return tag == TRUE;
            }
            if (tag == NUMBER || tag == INTEGER) {
                double n = number(tag);
                return c == int.class || c == Integer.class ? (Object) (int) n
                    : c == long.class || c == Long.class ? (Object) (long) n : (Object) n;
            }
            if (tag == STRING) {
                if (c == UiBytes.class) {
                    return UiBytes.copyOf(raw());
                }
                if (c == byte[].class) {
                    return raw();
                }
                String s = string();
                return c == String.class ? s : c == SchemaVersion.class ? SchemaVersion.parse(s) : word(c, s);
            }
            if (!c.isRecord()) {
                throw new IllegalArgumentException("a native value is no " + type + ": tag " + tag);
            }
            return record(Shape.of(c), tag, depth);
        }

        /** {@code of}: what the type parameters of a generic record stand for. */
        private Object record(Shape shape, byte tag, int depth, Type... of) {
            Object[] parts = new Object[shape.types.length];
            for (int i = 0; i < parts.length; i++) {
                parts[i] = absent(shape.types[i]);
            }
            int n = count();
            if (shape.list) {
                expect(tag, ARRAY, shape.type);
                for (int i = 0; i < n; i++) {
                    parts[i] = read(shape.types[i], depth + 1);
                }
                return shape.create(parts);
            }
            expect(tag, MAP, shape.type);
            Map<String, UiValue> unknown = null;
            for (int i = 0; i < n; i++) {
                at++; // the key's tag: always a string
                String key = string();
                Integer index = shape.index.get(key);
                if (index != null) {
                    parts[index] = read(shape.type(index, of), depth + 1);
                    continue;
                }
                UiValue v = value(depth + 1);
                if (shape.unknown >= 0) {
                    unknown = unknown == null ? new LinkedHashMap<>() : unknown;
                    unknown.put(key, v);
                }
            }
            if (shape.unknown >= 0) {
                parts[shape.unknown] = unknown == null ? Map.of() : unknown;
            }
            return shape.create(parts);
        }

        @SuppressWarnings("unchecked")
        private <T> Map<String, T> fields(Type of, int depth) {
            int n = count();
            Map<String, T> fields = LinkedHashMap.newLinkedHashMap(n);
            for (int i = 0; i < n; i++) {
                at++;
                String key = string();
                fields.put(key, (T) read(of, depth + 1));
            }
            return fields;
        }

        private static void expect(byte tag, byte wanted, Type type) {
            if (tag != wanted) {
                throw new IllegalArgumentException("a native value is no " + type + ": tag " + tag);
            }
        }

        private static Object word(Class<?> type, String word) {
            for (Object e : type.isEnum() ? type.getEnumConstants() : new Object[0]) {
                if ((e instanceof WireEnum w ? w.wire() : ((Enum<?>) e).name()).equals(word)) {
                    return e;
                }
            }
            throw new IllegalArgumentException("'" + word + "' is no " + type.getSimpleName());
        }

        private double number(byte tag) {
            return tag == NUMBER ? bytes.get(F64, advance(8)) : (double) bytes.get(I64, advance(8));
        }

        private long advance(long n) {
            long from = at;
            at += n;
            return from;
        }

        private int count() {
            int n = bytes.get(I32, advance(4));
            if (n < 0 || n > bytes.byteSize() - at) {
                throw new IllegalArgumentException("not an encoded value: length " + n);
            }
            return n;
        }

        private byte[] raw() {
            byte[] b = new byte[count()];
            MemorySegment.copy(bytes, I8, advance(b.length), b, 0, b.length);
            return b;
        }

        private String string() {
            return new String(raw(), StandardCharsets.UTF_8);
        }
    }

    // ── records ─────────────────────────────────────────────────────────────

    /** How a record type maps to fields. */
    private static final class Shape {
        private static final ClassValue<Shape> ALL = new ClassValue<>() {
            @Override
            protected Shape computeValue(Class<?> type) {
                return new Shape(type);
            }
        };

        final Class<?> type;
        final boolean list;
        final String[] names;
        final Type[] types;
        final Map<String, Integer> index = new HashMap<>();
        final int unknown;
        private final MethodHandle[] accessors;
        private final MethodHandle constructor;

        static Shape of(Class<?> type) {
            return ALL.get(type);
        }

        private Shape(Class<?> type) {
            this.type = type;
            list = type.isAnnotationPresent(WireList.class);
            RecordComponent[] components = type.getRecordComponents();
            names = new String[components.length];
            types = new Type[components.length];
            accessors = new MethodHandle[components.length];
            int rest = -1;
            try {
                MethodHandles.Lookup lookup = MethodHandles.privateLookupIn(type, MethodHandles.lookup());
                Class<?>[] raw = new Class<?>[components.length];
                for (int i = 0; i < components.length; i++) {
                    RecordComponent c = components[i];
                    WireName name = c.getAnnotation(WireName.class);
                    names[i] = name == null ? c.getName() : name.value();
                    types[i] = c.getGenericType();
                    raw[i] = c.getType();
                    accessors[i] = lookup.unreflect(c.getAccessor())
                        .asType(MethodType.methodType(Object.class, Object.class));
                    if (c.getName().equals("unknown")) {
                        rest = i;
                    } else {
                        index.put(names[i], i);
                    }
                }
                Constructor<?> canonical = type.getDeclaredConstructor(raw);
                constructor = lookup.unreflectConstructor(canonical).asSpreader(Object[].class, raw.length)
                    .asType(MethodType.methodType(Object.class, Object[].class));
            } catch (ReflectiveOperationException e) {
                throw new IllegalStateException("no access to record " + type, e);
            }
            unknown = rest;
        }

        Type type(int i, Type[] parameters) {
            if (types[i] instanceof TypeVariable<?> v) {
                return parameters[Arrays.asList(type.getTypeParameters()).indexOf(v)];
            }
            return types[i];
        }

        Object[] parts(Record r) {
            Object[] out = new Object[accessors.length];
            try {
                for (int i = 0; i < out.length; i++) {
                    out[i] = (Object) accessors[i].invokeExact((Object) r);
                }
            } catch (Throwable t) {
                throw rethrow(t);
            }
            return out;
        }

        Object create(Object[] parts) {
            try {
                return (Object) constructor.invokeExact(parts);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        private static RuntimeException rethrow(Throwable t) {
            if (t instanceof Error e) {
                throw e;
            }
            return t instanceof RuntimeException r ? r : new IllegalStateException(t);
        }
    }
}
