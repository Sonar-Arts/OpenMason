package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.UiHost;

import java.io.FileNotFoundException;
import java.io.IOException;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;
import java.lang.ref.Reference;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicReference;

/**
 * One imported UI document (docs/ui-program/ui-native.md section 6): what a game opens screens from, as often as it
 * likes. It is native and never changes; any thread. Freed by {@link #close}, or when nobody holds it any more; screens
 * that are open keep what they need.
 */
public final class UiDocument implements AutoCloseable {

    private static final Cleaner CLEANER = Cleaner.create();

    private final UiContent content;
    private final String id;
    private final List<UiFinding> findings;
    private final AtomicReference<MemorySegment> address;
    private final Cleaner.Cleanable freed;

    private UiDocument(UiContent content, NativeUi.Outcome made) {
        this.content = content;
        id = Wire.text(Wire.get(made.report(), "id"));
        findings = UiFinding.list(Wire.get(made.report(), "findings"));
        AtomicReference<MemorySegment> held = new AtomicReference<>(made.address());
        address = held;
        freed = CLEANER.register(this, () -> NativeUi.release(held.getAndSet(null)));
    }

    /**
     * The screen at {@code path}: its source, run through the editor's own export against the game's content (the way
     * Unity imports a source asset), its shared assets left where they are.
     *
     * @param name what messages call it
     * @param id   the document id it has to have
     * @param read reads everything the screen is made of, in place of the content's opener
     * @throws FileNotFoundException when there is no such file
     * @throws UiFormatException     when the source is invalid, declares another id, or its import is blocked
     */
    public static UiDocument screen(UiContent content, String name, String path, String id, UiContent.Opener read)
            throws IOException {
        return load(content, read, Map.of("content", content.wire(), "name", name, "path", path, "id", id));
    }

    /**
     * The bytes of an {@code .omui} or {@code .sbui}.
     *
     * @param exported as a game ships it, with its own resolution table; else as its author's document
     */
    public static UiDocument of(UiContent content, byte[] bytes, boolean exported) throws IOException {
        return load(content, content.opener(), Map.of("content", content.wire(), "bytes", bytes, "exported", exported));
    }

    /**
     * A document written out in place: {@code {manifest: {documentId}, document: {root}, styles: {id: sheet},
     * scripts: {id: source}, graphs, animations, stateMachines, dependencies}}, each part as its file in an
     * {@code .omui} has it.
     */
    public static UiDocument json(UiContent content, String json, boolean exported) throws IOException {
        return load(content, content.opener(), Map.of("content", content.wire(), "json", json, "exported", exported));
    }

    private static UiDocument load(UiContent content, UiContent.Opener read, Map<String, Object> setup)
            throws IOException {
        NativeUi.Outcome made = NativeUi.load(setup, read);
        if (made.address() == null) {
            String what = Wire.text(Wire.get(made.report(), "what"));
            if (Wire.flag(Wire.get(made.report(), "missing"))) {
                throw new FileNotFoundException(what);
            }
            throw new UiFormatException(what, UiFinding.list(Wire.get(made.report(), "findings")));
        }
        return new UiDocument(content, made);
    }

    public String id() {
        return id;
    }

    /** What the import had to say: warnings and notes. */
    public List<UiFinding> findings() {
        return findings;
    }

    UiContent content() {
        return content;
    }

    /** Whether {@code host} can run it: its contracts, providers and data, and every shared asset. */
    public List<UiFinding> check(UiHost host) {
        try {
            return UiFinding.list(NativeUi.check(address(), host.address(), content.opener()));
        } finally {
            Reference.reachabilityFence(this);
            Reference.reachabilityFence(host);
        }
    }

    /** Keep this object reachable for as long as it is used. */
    MemorySegment address() {
        MemorySegment a = address.get();
        if (a == null) {
            throw new IllegalStateException("UI document " + id + " is closed");
        }
        return a;
    }

    @Override
    public void close() {
        freed.clean();
    }

    @Override
    public String toString() {
        return "UiDocument[" + id + "]";
    }
}
