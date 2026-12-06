package com.openmason.engine.toolcatalog;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.nio.charset.StandardCharsets;

import static com.openmason.engine.toolcatalog.CendaToolCatalog.I32;

/**
 * A tool server's catalog (Cenda {@code ct_*}, OpenMason #176): which tools a session lists, how the model finds and
 * loads the others. The native side owns the groups, byte costs, per-session enabled sets, the {@code tools/list}
 * text, the search, the catalog's own five tools ({@code tool_catalog}, {@code tool_search}, {@code tools_enable},
 * {@code tools_disable}, {@code tool_call}) and the check of a {@code tool_call} against the target's input schema;
 * see {@code cenda/tool_catalog.h}. This class only marshals.
 *
 * <p>Define the surface in listing order ({@link #addGroup}, {@link #addTool}, {@link #addProfile}), then
 * {@link #seal()}. Thread-safe: calls are serialized, so {@link #close()} never frees a catalog in use.
 */
public final class ToolCatalog implements AutoCloseable {

    /** What failed in a call the model made, with a message written for it. */
    public static final class CallException extends IllegalArgumentException {
        private final Kind kind;

        CallException(Kind kind, String message) {
            super(message);
            this.kind = kind;
        }

        public Kind kind() {
            return kind;
        }
    }

    /** Why a call was refused. */
    public enum Kind {
        /** Malformed arguments. */
        ARGUMENTS,
        /** No such group, profile or tool. */
        UNKNOWN,
        /** {@code tool_call} arguments that do not fit the tool's input schema. */
        SCHEMA
    }

    /** The result of one of the catalog's own tools. */
    public record MetaResult(String json, boolean listChanged) {
    }

    private MemorySegment handle;

    private ToolCatalog(MemorySegment handle) {
        this.handle = handle;
    }

    /** True when the native catalog is usable on this machine. */
    public static boolean isAvailable() {
        return CendaToolCatalog.isAvailable();
    }

    /** An empty, unsealed catalog. Throws when the native library is unavailable. */
    public static ToolCatalog create() {
        CendaToolCatalog.requireAvailable();
        try {
            MemorySegment h = (MemorySegment) CendaToolCatalog.CREATE.invokeExact();
            if (h.equals(MemorySegment.NULL)) throw new IllegalStateException(CendaToolCatalog.lastError());
            return new ToolCatalog(h);
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** A group; {@code core} groups are always listed. */
    public synchronized void addGroup(String id, String summary, boolean core) {
        try (Arena arena = Arena.ofConfined()) {
            check((int) CendaToolCatalog.ADD_GROUP.invokeExact(handle(), utf8(arena, id), utf8(arena, summary),
                core ? CendaToolCatalog.GROUP_CORE : 0));
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** A tool of a group added before; {@code schemaJson} is its input schema. */
    public synchronized void addTool(String group, String name, String description, String schemaJson) {
        try (Arena arena = Arena.ofConfined()) {
            byte[] schema = schemaJson.getBytes(StandardCharsets.UTF_8);
            MemorySegment schemaSeg = arena.allocate(Math.max(1, schema.length));
            MemorySegment.copy(schema, 0, schemaSeg, java.lang.foreign.ValueLayout.JAVA_BYTE, 0, schema.length);
            check((int) CendaToolCatalog.ADD_TOOL.invokeExact(handle(), utf8(arena, group), utf8(arena, name),
                utf8(arena, description), schemaSeg, (long) schema.length));
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** A named set of groups ({@code groups} comma-separated; ids of groups that do not exist are skipped). */
    public synchronized void addProfile(String name, String summary, String groups) {
        try (Arena arena = Arena.ofConfined()) {
            check((int) CendaToolCatalog.ADD_PROFILE.invokeExact(handle(), utf8(arena, name), utf8(arena, summary),
                utf8(arena, groups)));
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** Ends the definition: adds the catalog's own tools and computes the byte costs. */
    public synchronized void seal() {
        try {
            check((int) CendaToolCatalog.SEAL.invokeExact(handle()));
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** Groups, the catalog's own included. */
    public synchronized int groupCount() {
        try {
            return check((int) CendaToolCatalog.GROUP_COUNT.invokeExact(handle()));
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** Tools, the catalog's own included. */
    public synchronized int toolCount() {
        try {
            return check((int) CendaToolCatalog.TOOL_COUNT.invokeExact(handle()));
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** Listing cost of a group in bytes; null or "" = of the whole surface. */
    public synchronized long groupBytes(String group) {
        try (Arena arena = Arena.ofConfined()) {
            long bytes = (long) CendaToolCatalog.GROUP_BYTES.invokeExact(handle(), utf8(arena, group));
            if (bytes < 0) check((int) bytes);
            return bytes;
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** Tools a fresh session lists. */
    public synchronized int defaultToolCount() {
        try {
            return check((int) CendaToolCatalog.DEFAULT_TOOL_COUNT.invokeExact(handle()));
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** Size in bytes of a fresh session's {@code tools/list}. */
    public synchronized long defaultBytes() {
        try {
            long bytes = (long) CendaToolCatalog.DEFAULT_BYTES.invokeExact(handle());
            if (bytes < 0) check((int) bytes);
            return bytes;
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** True for the catalog's own tools. */
    public synchronized boolean isMeta(String name) {
        if (name == null) return false;
        try (Arena arena = Arena.ofConfined()) {
            return (int) CendaToolCatalog.IS_META.invokeExact(handle(), utf8(arena, name)) != 0;
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** The group of a tool, or null when there is no such tool. */
    public synchronized String groupOf(String tool) {
        try (Arena arena = Arena.ofConfined()) {
            return CendaToolCatalog.takeText(
                (MemorySegment) CendaToolCatalog.TOOL_GROUP.invokeExact(handle(), utf8(arena, tool)));
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /**
     * Opens a session with {@code preset} (comma-separated group ids / profile names, may be null) enabled.
     *
     * @return false when it already existed (the preset is then ignored)
     */
    public synchronized boolean openSession(String session, String preset) {
        try (Arena arena = Arena.ofConfined()) {
            return check((int) CendaToolCatalog.SESSION_OPEN.invokeExact(handle(), utf8(arena, session),
                utf8(arena, preset))) == 1;
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** Forgets a session; false when there was none. */
    public synchronized boolean closeSession(String session) {
        try (Arena arena = Arena.ofConfined()) {
            return check((int) CendaToolCatalog.SESSION_CLOSE.invokeExact(handle(), utf8(arena, session))) == 1;
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    public synchronized int sessionCount() {
        try {
            return check((int) CendaToolCatalog.SESSION_COUNT.invokeExact(handle()));
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /** {@code {"tools":[...]}} for a session (null = the default session). */
    public synchronized String toolsList(String session) {
        try (Arena arena = Arena.ofConfined()) {
            String text = CendaToolCatalog.takeText(
                (MemorySegment) CendaToolCatalog.TOOLS_LIST.invokeExact(handle(), utf8(arena, session)));
            if (text == null) throw new IllegalStateException(CendaToolCatalog.lastError());
            return text;
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /**
     * Runs {@code tool_catalog}, {@code tool_search}, {@code tools_enable} or {@code tools_disable} for a session.
     *
     * @throws CallException with a message for the model when the arguments are refused
     */
    public synchronized MetaResult metaCall(String session, String name, String argsJson) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment flags = arena.allocate(I32);
            MemorySegment status = arena.allocate(I32);
            MemorySegment text = (MemorySegment) CendaToolCatalog.META_CALL.invokeExact(handle(),
                utf8(arena, session), utf8(arena, name), utf8(arena, argsJson), -1L, flags, status);
            if (text.equals(MemorySegment.NULL)) throw refused(status.get(I32, 0));
            return new MetaResult(CendaToolCatalog.takeText(text),
                (flags.get(I32, 0) & CendaToolCatalog.CALL_LIST_CHANGED) != 0);
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    /**
     * Resolves a {@code tool_call {name, arguments}}: the tool exists and the arguments fit its input schema.
     *
     * @return {@code {"name":..,"arguments":{..}}}
     * @throws CallException ({@link Kind#UNKNOWN} for a tool that does not exist) with a message for the model
     */
    public synchronized String resolveCall(String argsJson) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment status = arena.allocate(I32);
            MemorySegment text = (MemorySegment) CendaToolCatalog.RESOLVE_CALL.invokeExact(handle(),
                utf8(arena, argsJson), -1L, status);
            if (text.equals(MemorySegment.NULL)) throw refused(status.get(I32, 0));
            return CendaToolCatalog.takeText(text);
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        }
    }

    @Override
    public synchronized void close() {
        if (handle == null) return;
        try {
            CendaToolCatalog.DESTROY.invokeExact(handle);
        } catch (Throwable t) {
            throw CendaToolCatalog.rethrow(t);
        } finally {
            handle = null;
        }
    }

    private MemorySegment handle() {
        MemorySegment h = handle;
        if (h == null) throw new IllegalStateException("tool catalog is closed");
        return h;
    }

    private static MemorySegment utf8(Arena arena, String s) {
        return s == null ? MemorySegment.NULL : arena.allocateFrom(s, StandardCharsets.UTF_8);
    }

    private static CallException refused(int status) {
        String message = CendaToolCatalog.lastError();
        if (status == CendaToolCatalog.ERR_STATE) throw new IllegalStateException(message);
        Kind kind = status == CendaToolCatalog.ERR_UNKNOWN ? Kind.UNKNOWN
            : status == CendaToolCatalog.ERR_INVALID ? Kind.SCHEMA : Kind.ARGUMENTS;
        return new CallException(kind, message);
    }

    private static int check(int rc) {
        if (rc >= 0) return rc;
        String message = CendaToolCatalog.lastError();
        if (rc == CendaToolCatalog.ERR_STATE) throw new IllegalStateException(message);
        throw new IllegalArgumentException(message);
    }
}
