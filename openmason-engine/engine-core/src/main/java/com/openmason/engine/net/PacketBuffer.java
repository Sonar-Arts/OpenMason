package com.openmason.engine.net;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;

import static com.openmason.engine.net.MasonNet.rethrow;

/**
 * The body of a packet in native memory, written at its end and read from its start; numbers are big endian. Every read checks
 * that the bytes are there, and everything with a length has a limit checked before memory is taken for it, so hostile bytes end in
 * a {@link PacketException} and nothing else. Used by one thread at a time.
 */
public final class PacketBuffer {

    private static final ValueLayout.OfByte I8 = ValueLayout.JAVA_BYTE;
    private static final ValueLayout.OfShort I16 = ValueLayout.JAVA_SHORT_UNALIGNED.withOrder(ByteOrder.BIG_ENDIAN);
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT_UNALIGNED.withOrder(ByteOrder.BIG_ENDIAN);
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG_UNALIGNED.withOrder(ByteOrder.BIG_ENDIAN);

    private MemorySegment memory;
    private long at, end;
    /** The blob methods of who reads what is written here. */
    private int peerMethods;
    /** A blob at the end may stay as it is: whoever sends this writes it ({@code mnt_send_blob}). */
    private boolean keepBlobRaw;
    /** Where such raw bytes start; -1 = there are none. */
    private long rawBlobAt = -1;
    /** A blob was written: nothing may follow it. */
    private boolean full;

    public PacketBuffer() {
        this(256);
    }

    /** An empty buffer with room for {@code bytes}; it grows. */
    public PacketBuffer(long bytes) {
        memory = Arena.ofAuto().allocate(Math.max(16, bytes));
    }

    /** A buffer that holds {@code bytes}. */
    public static PacketBuffer of(byte[] bytes) {
        PacketBuffer b = new PacketBuffer(bytes.length);
        b.writeBytes(bytes);
        return b;
    }

    /** Blob methods this process reads, a bit each: what a handshake tells the other side ({@link #setPeerMethods}). */
    public static int blobMethods() {
        return MasonNet.BLOB_METHODS;
    }

    /** Compress for a reader of these methods ({@link #blobMethods}); 0, as at the start, = not at all. */
    public PacketBuffer setPeerMethods(int methods) {
        peerMethods = methods;
        return this;
    }

    /** Empties it, for the next packet. */
    PacketBuffer clear() {
        at = end = 0;
        peerMethods = 0;
        keepBlobRaw = false;
        rawBlobAt = -1;
        full = false;
        return this;
    }

    PacketBuffer keepBlobRaw() {
        keepBlobRaw = true;
        return this;
    }

    int peerMethods() {
        return peerMethods;
    }

    /** Where the raw bytes of the blob at the end start, from the first unread byte; -1 = no blob was left raw. */
    int rawBlobAt() {
        return rawBlobAt < 0 ? -1 : (int) (rawBlobAt - at);
    }

    /** Makes it read {@code length} bytes of somebody else's memory. */
    PacketBuffer view(MemorySegment bytes, long from, long length) {
        memory = bytes;
        at = from;
        end = from + length;
        return this;
    }

    MemorySegment unread() {
        return memory.asSlice(at, end - at);
    }

    public boolean isReadable() {
        return at < end;
    }

    public int readableBytes() {
        return (int) (end - at);
    }

    /** The unread bytes, which stay unread. */
    public byte[] toByteArray() {
        return unread().toArray(I8);
    }

    // ---- writing

    private long grow(long bytes) {
        if (full) throw new IllegalStateException("a blob is the last thing in a packet");
        long from = end;
        if (end + bytes > memory.byteSize()) {
            MemorySegment larger = Arena.ofAuto().allocate(Math.max(end + bytes, memory.byteSize() * 2));
            MemorySegment.copy(memory, 0, larger, 0, end);
            memory = larger;
        }
        end += bytes;
        return from;
    }

    public void writeByte(int value) {
        long to = grow(1);
        memory.set(I8, to, (byte) value);
    }

    public void writeBoolean(boolean value) {
        writeByte(value ? 1 : 0);
    }

    public void writeShort(int value) {
        long to = grow(2);
        memory.set(I16, to, (short) value);
    }

    public void writeInt(int value) {
        long to = grow(4);
        memory.set(I32, to, value);
    }

    public void writeLong(long value) {
        long to = grow(8);
        memory.set(I64, to, value);
    }

    public void writeFloat(float value) {
        writeInt(Float.floatToRawIntBits(value));
    }

    public void writeDouble(double value) {
        writeLong(Double.doubleToRawLongBits(value));
    }

    /** All of {@code bytes}, without their length. */
    public void writeBytes(byte[] bytes) {
        long to = grow(bytes.length);
        MemorySegment.copy(bytes, 0, memory, I8, to, bytes.length);
    }

    /** An unsigned LEB128 number: 1 byte below 128, 5 for a negative one. */
    public void writeVarInt(int value) {
        while ((value & ~0x7F) != 0) {
            writeByte((value & 0x7F) | 0x80);
            value >>>= 7;
        }
        writeByte(value);
    }

    /** UTF-8 behind its length in bytes; null = "". Throws over {@code maxChars}. */
    public void writeString(String s, int maxChars) {
        String text = s == null ? "" : s;
        if (text.length() > maxChars) {
            throw new PacketException("String exceeds " + maxChars + " chars (got " + text.length() + ")");
        }
        byte[] bytes = text.getBytes(StandardCharsets.UTF_8);
        writeVarInt(bytes.length);
        writeBytes(bytes);
    }

    /** Bytes behind their length. Throws over {@code maxLength}. */
    public void writeByteArray(byte[] bytes, int maxLength) {
        if (bytes.length > maxLength) {
            throw new PacketException("Byte array exceeds " + maxLength + " (got " + bytes.length + ")");
        }
        writeVarInt(bytes.length);
        writeBytes(bytes);
    }

    /** The unread bytes of {@code raw}, compressed when the peer reads that and it helps. The last thing in a packet. */
    public void writeBlob(PacketBuffer raw, int maxRawBytes) {
        long length = raw.readableBytes();
        if (length > maxRawBytes) throw new PacketException("Blob exceeds " + maxRawBytes + " (got " + length + ")");
        if (keepBlobRaw) {
            long to = grow(length);
            MemorySegment.copy(raw.memory, raw.at, memory, to, length);
            rawBlobAt = to;
            full = true;
            return;
        }
        try {
            long bound = MasonNet.check((long) MasonNet.BLOB_BOUND.invokeExact(length));
            long to = grow(bound);
            end = to + MasonNet.check((long) MasonNet.BLOB_WRITE.invokeExact(memory.asSlice(to), bound, raw.unread(), length,
                peerMethods));
            full = true;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    // ---- reading

    private long take(long bytes) {
        if (bytes < 0 || end - at < bytes) throw new PacketException("Truncated packet: need " + bytes + ", have " + (end - at));
        long from = at;
        at += bytes;
        return from;
    }

    public byte readByte() {
        return memory.get(I8, take(1));
    }

    public int readUnsignedByte() {
        return readByte() & 0xFF;
    }

    public boolean readBoolean() {
        return readByte() != 0;
    }

    public short readShort() {
        return memory.get(I16, take(2));
    }

    public int readInt() {
        return memory.get(I32, take(4));
    }

    public long readLong() {
        return memory.get(I64, take(8));
    }

    public float readFloat() {
        return Float.intBitsToFloat(readInt());
    }

    public double readDouble() {
        return Double.longBitsToDouble(readLong());
    }

    /** Fills {@code into}. */
    public void readBytes(byte[] into) {
        MemorySegment.copy(memory, I8, take(into.length), into, 0, into.length);
    }

    public int readVarInt() {
        int value = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            byte b = readByte();
            value |= (b & 0x7F) << shift;
            if ((b & 0x80) == 0) return value;
        }
        throw new PacketException("VarInt too large");
    }

    public String readString(int maxChars) {
        int length = readVarInt();
        if (length < 0 || length > maxChars * 4L) throw new PacketException("String byte length out of range: " + length);
        String s = new String(bytes(length), StandardCharsets.UTF_8);
        if (s.length() > maxChars) throw new PacketException("String exceeds " + maxChars + " chars (got " + s.length() + ")");
        return s;
    }

    public byte[] readByteArray(int maxLength) {
        int length = readVarInt();
        if (length < 0 || length > maxLength) throw new PacketException("Byte array length out of range: " + length);
        return bytes(length);
    }

    /** What {@link #writeBlob} was given, in a buffer of its own. */
    public PacketBuffer readBlob(int maxRawBytes) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment lengths = arena.allocate(16);
            MemorySegment in = unread();
            if ((int) MasonNet.BLOB_MEASURE.invokeExact(in, in.byteSize(), (long) maxRawBytes, lengths, lengths.asSlice(8)) < 0) {
                throw new PacketException("Not a blob of up to " + maxRawBytes + " bytes");
            }
            long length = lengths.get(ValueLayout.JAVA_LONG, 0), rawLength = lengths.get(ValueLayout.JAVA_LONG, 8);
            PacketBuffer raw = new PacketBuffer(rawLength);
            if ((int) MasonNet.BLOB_READ.invokeExact(in, length, raw.memory, rawLength) < 0) throw new PacketException("Corrupt blob");
            raw.end = rawLength;
            at += length;
            return raw;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private byte[] bytes(int length) {
        long from = take(length); // before the array is made
        byte[] bytes = new byte[length];
        MemorySegment.copy(memory, I8, from, bytes, 0, length);
        return bytes;
    }
}
