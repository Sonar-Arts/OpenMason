package com.openmason.engine.ui.runtime;

import com.openmason.engine.format.omui.UiValue;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * {@link UiValue}s as they cross to native code: a tag byte, then little-endian content (mason/ui.h). Encodes into
 * memory it keeps and grows; decoding reads a buffer the native side owns.
 */
final class ValueCodec {

    private static final byte NIL = 0x00;
    private static final byte FALSE = 0x01;
    private static final byte TRUE = 0x02;
    private static final byte NUMBER = 0x03;
    private static final byte INTEGER = 0x04;
    private static final byte STRING = 0x05;
    private static final byte ARRAY = 0x06;
    private static final byte MAP = 0x07;

    private static final int MAX_DEPTH = 256;
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT_UNALIGNED;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG_UNALIGNED;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE_UNALIGNED;

    private final Arena arena;
    private MemorySegment segment;
    private long position;

    ValueCodec(Arena arena) {
        this.arena = arena;
        segment = arena.allocate(1 << 12, 8);
    }

    // ── encoding ────────────────────────────────────────────────────────────

    /** Replaces what was encoded before; read it at {@link #segment}, {@link #length} bytes. */
    ValueCodec encode(UiValue v) {
        position = 0;
        write(v);
        return this;
    }

    MemorySegment segment() {
        return segment;
    }

    long length() {
        return position;
    }

    private void write(UiValue v) {
        switch (v) {
            case UiValue.Null n -> tag(NIL);
            case UiValue.Bool b -> tag(b.value() ? TRUE : FALSE);
            case UiValue.Num n -> {
                tag(NUMBER);
                ensure(8);
                segment.set(F64, position, n.value());
                position += 8;
            }
            case UiValue.Str s -> {
                tag(STRING);
                string(s.value());
            }
            case UiValue.Arr a -> {
                tag(ARRAY);
                length(a.items().size());
                a.items().forEach(this::write);
            }
            case UiValue.Obj o -> {
                tag(MAP);
                length(o.fields().size());
                o.fields().forEach((key, value) -> {
                    tag(STRING);
                    string(key);
                    write(value);
                });
            }
        }
    }

    private void tag(byte t) {
        ensure(1);
        segment.set(ValueLayout.JAVA_BYTE, position++, t);
    }

    private void length(int n) {
        ensure(4);
        segment.set(I32, position, n);
        position += 4;
    }

    /** Unpaired surrogates become {@code ?}. */
    private void string(String s) {
        byte[] utf8 = s.getBytes(StandardCharsets.UTF_8);
        length(utf8.length);
        ensure(utf8.length);
        MemorySegment.copy(utf8, 0, segment, ValueLayout.JAVA_BYTE, position, utf8.length);
        position += utf8.length;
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
    static UiValue decode(MemorySegment bytes, long length) {
        return length == 0 ? UiValue.NULL : new Reader(bytes.reinterpret(length)).read(0);
    }

    private static final class Reader {
        private final MemorySegment bytes; // bounds-checked: a broken length cannot read past the buffer
        private long at;

        Reader(MemorySegment bytes) {
            this.bytes = bytes;
        }

        UiValue read(int depth) {
            if (depth > MAX_DEPTH) {
                throw new IllegalArgumentException("a native value is nested too deeply");
            }
            byte tag = bytes.get(ValueLayout.JAVA_BYTE, at++);
            return switch (tag) {
                case NIL -> UiValue.NULL;
                case FALSE -> UiValue.FALSE;
                case TRUE -> UiValue.TRUE;
                case NUMBER -> UiValue.of(bytes.get(F64, advance(8)));
                case INTEGER -> UiValue.of((double) bytes.get(I64, advance(8)));
                case STRING -> UiValue.of(string());
                case ARRAY -> {
                    int n = length();
                    List<UiValue> items = new ArrayList<>(n);
                    for (int i = 0; i < n; i++) {
                        items.add(read(depth + 1));
                    }
                    yield new UiValue.Arr(items);
                }
                case MAP -> {
                    int n = length();
                    Map<String, UiValue> fields = LinkedHashMap.newLinkedHashMap(n);
                    for (int i = 0; i < n; i++) {
                        at++; // the key's tag: always a string
                        String key = string();
                        fields.put(key, read(depth + 1));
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

        private int length() {
            int n = bytes.get(I32, advance(4));
            if (n < 0 || n > bytes.byteSize() - at) {
                throw new IllegalArgumentException("not an encoded value: length " + n);
            }
            return n;
        }

        private String string() {
            byte[] utf8 = new byte[length()];
            MemorySegment.copy(bytes, ValueLayout.JAVA_BYTE, advance(utf8.length), utf8, 0, utf8.length);
            return new String(utf8, StandardCharsets.UTF_8);
        }
    }
}
