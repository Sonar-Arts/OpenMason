package com.openmason.engine.replication;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * What a host replicates about its entities beyond where they are: per entity type a list of fields, each with the
 * value a fresh copy starts at. Server and client are made from the same schema, which is thereby part of the host's
 * protocol version. Immutable once {@linkplain Builder#build() built}.
 */
public final class ReplicationSchema {

    /** One replicated value. Fields are numbered in the order they are registered, from 0. */
    public record Field(boolean isText, long defaultInteger, String defaultText, boolean common, boolean resync) {

        /** A whole number; the host packs whatever it means into it. */
        public static Field integer(long defaultValue) {
            return new Field(false, defaultValue, "", false, false);
        }

        /** A text of at most 4096 bytes. */
        public static Field text(String defaultValue) {
            return new Field(true, 0, defaultValue, false, false);
        }

        /** Has few different values (a clip's name): each is sent once per connection, then as one byte. */
        public Field ofFewValues() {
            return new Field(isText, defaultInteger, defaultText, true, resync);
        }

        /** Sent again with every absolute pose, so a copy that strayed by itself is put right. */
        public Field resynced() {
            return new Field(isText, defaultInteger, defaultText, common, true);
        }
    }

    private static final long FIELD_BYTES = 24;

    private final Map<Integer, List<Field>> types;

    private ReplicationSchema(Map<Integer, List<Field>> types) {
        this.types = types;
    }

    public static Builder builder() {
        return new Builder();
    }

    public static final class Builder {
        private final Map<Integer, List<Field>> types = new HashMap<>();

        /** Registers entity type {@code type} (&gt;= 0) with at most 8 fields. */
        public Builder type(int type, Field... fields) {
            if (types.putIfAbsent(type, List.of(fields)) != null) {
                throw new IllegalArgumentException("entity type " + type + " is already registered");
            }
            return this;
        }

        public ReplicationSchema build() {
            return new ReplicationSchema(Map.copyOf(types));
        }
    }

    /** The fields of a type. */
    List<Field> fields(int type) {
        List<Field> fields = types.get(type);
        if (fields == null) throw new IllegalArgumentException("entity type " + type + " is not registered");
        return fields;
    }

    /** Hands {@code use} a native copy that lives as long as the call. */
    MemorySegment create(NativeFactory use) {
        MasonReplication.require();
        MemorySegment schema = null;
        try (Arena arena = Arena.ofConfined()) {
            schema = MasonReplication.created((MemorySegment) MasonReplication.SCHEMA_CREATE.invokeExact());
            for (Map.Entry<Integer, List<Field>> type : types.entrySet()) {
                List<Field> fields = type.getValue();
                MemorySegment out = arena.allocate(FIELD_BYTES * Math.max(1, fields.size()), 8);
                for (int i = 0; i < fields.size(); i++) {
                    Field f = fields.get(i);
                    long at = i * FIELD_BYTES;
                    out.set(MasonReplication.I32, at, f.isText() ? 1 : 0);
                    out.set(MasonReplication.I32, at + 4, (f.resync() ? 1 : 0) | (f.common() ? 2 : 0));
                    out.set(MasonReplication.I64, at + 8, f.defaultInteger());
                    out.set(MasonReplication.ADDR, at + 16, arena.allocateFrom(f.defaultText()));
                }
                MasonReplication.check((int) MasonReplication.SCHEMA_TYPE.invokeExact(schema, (int) type.getKey(), out,
                    fields.size()));
            }
            return MasonReplication.created(use.create(schema, arena));
        } catch (Throwable t) {
            throw MasonReplication.rethrow(t);
        } finally {
            if (schema != null) new MasonReplication.Destroy(MasonReplication.SCHEMA_DESTROY, schema).run();
        }
    }

    @FunctionalInterface
    interface NativeFactory {
        MemorySegment create(MemorySegment schema, Arena arena) throws Throwable;
    }
}
