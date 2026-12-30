package com.openmason.engine.ui.data;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collection;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Values as they cross to native code: a tag byte, then little-endian content (mason/lua_host.h). Encodes into memory
 * it keeps and grows; decoding reads a buffer the native side owns.
 */
public final class ValueCodec {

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

    public ValueCodec(Arena arena) {
        this.arena = arena;
        segment = arena.allocate(1 << 12, 8);
    }

    // ── encoding ────────────────────────────────────────────────────────────

    /**
     * Replaces what was encoded before; read it at {@link #segment}, {@link #length} bytes.
     *
     * @param value a {@link UiValue}, null, text, a number, a boolean, {@code byte[]} (text of any bytes), or lists and
     *              maps by name of those
     */
    public ValueCodec encode(Object value) {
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
            case byte[] b -> bytes(b);
            case Collection<?> c -> list(c);
            case Map<?, ?> m -> map(m);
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
            string((String) key);
            write(value);
        });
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
                case NUMBER -> UiValue.of(bytes.get(F64, advance(8)));
                case INTEGER -> UiValue.of((double) bytes.get(I64, advance(8)));
                case STRING -> UiValue.of(string());
                case ARRAY -> {
                    int n = count();
                    List<UiValue> items = new ArrayList<>(n);
                    for (int i = 0; i < n; i++) {
                        items.add(value(depth + 1));
                    }
                    yield new UiValue.Arr(items);
                }
                case MAP -> {
                    int n = count();
                    Map<String, UiValue> fields = LinkedHashMap.newLinkedHashMap(n);
                    for (int i = 0; i < n; i++) {
                        at++; // the key's tag: always a string
                        String key = string();
                        fields.put(key, value(depth + 1));
                    }
                    yield new UiValue.Obj(fields);
                }
                default -> throw new IllegalArgumentException("not an encoded value: tag " + tag);
            };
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

        private String string() {
            byte[] b = new byte[count()];
            MemorySegment.copy(bytes, I8, advance(b.length), b, 0, b.length);
            return new String(b, StandardCharsets.UTF_8);
        }
    }
}
