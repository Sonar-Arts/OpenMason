package com.openmason.engine.assets;

import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.BooleanSupplier;

import static org.junit.jupiter.api.Assertions.*;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The asset registry (#133) through its Java binding: a host whose "models" are text files that name their "textures",
 * read from a folder. What the native side decides on its own is covered by cenda/tests/asset_registry_test.cpp.
 */
@Timeout(60)
class AssetRegistryTest {

    /** A stand-in for something with a GPU side. */
    private static final class Texture {
        final String pixels;
        boolean uploaded, freed;

        Texture(String pixels) {
            this.pixels = pixels;
        }
    }

    private record Model(String name, List<Texture> textures) {
    }

    @TempDir
    Path dir;

    private AssetRegistry assets;
    private AssetType<Texture> textures;
    private AssetType<Model> models;
    private final AtomicInteger textureLoads = new AtomicInteger();

    @BeforeEach
    void open() throws IOException {
        assumeTrue(AssetRegistry.isAvailable(), AssetRegistry::unavailableReason);
        write("skin.tex", "brown");
        write("cow.mdl", "cow /skin.tex");
        assets = registry(2);
    }

    private AssetRegistry registry(int workers) {
        AssetRegistry r = new AssetRegistry(AssetSource.overlay(dir, AssetSource.resources(p -> null, n -> null)), workers);
        textures = r.type("texture", load -> {
            textureLoads.incrementAndGet();
            return new Texture(new String(load.read(load.id()), StandardCharsets.UTF_8));
        }, (id, t) -> {
            if (t.pixels.equals("too big")) throw new IOException("no room for " + id);
            t.uploaded = true;
        }, t -> t.freed = true);
        models = r.type("model", load -> {
            String[] words = new String(load.read(load.id()), StandardCharsets.UTF_8).split(" ");
            List<Texture> used = new ArrayList<>();
            for (int i = 1; i < words.length; i++) used.add(load.require(textures, words[i]));
            return new Model(words[0], List.copyOf(used));
        });
        return r;
    }

    @AfterEach
    void close() {
        if (assets != null) assets.close();
    }

    private void write(String name, String text) throws IOException {
        Path file = dir.resolve(name);
        Files.createDirectories(file.getParent());
        Files.writeString(file, text);
    }

    private void change(String name, String text) throws IOException {
        write(name, text);
        assets.changed("/" + name, AssetRegistry.Change.MODIFIED);
    }

    private void updateUntil(BooleanSupplier done) throws InterruptedException {
        while (!done.getAsBoolean()) {
            assets.update(Long.MAX_VALUE);
            Thread.sleep(1);
        }
    }

    @Test
    void loadsSharesAndUnloads() throws Exception {
        Asset<Model> a = assets.acquire(models, "/cow.mdl");
        Asset<Model> b = assets.acquire(models, "/cow.mdl");
        Model cow = a.get();
        assertEquals("cow", cow.name());
        assertSame(cow, b.get());
        assertSame(cow, b.getIfReady());
        Texture skin = cow.textures().getFirst();
        assertTrue(skin.uploaded, "a model is ready after its textures' finish step");
        assertEquals(1, textureLoads.get());

        a.close();
        a.close(); // a reference is given back once
        assets.update(Long.MAX_VALUE);
        assertFalse(skin.freed);
        b.close();
        assets.update(Long.MAX_VALUE);
        assertTrue(skin.freed);
        assertEquals(0, assets.stats().assets());
    }

    @Test
    void worksWithoutWorkers() {
        assets.close();
        assets = registry(0);
        try (Asset<Model> cow = assets.acquire(models, "/cow.mdl"); Asset<Model> other = assets.acquire(models, "/no.mdl")) {
            assertFalse(cow.isReady());
            assertNull(cow.getIfReady());
            assertEquals("brown", cow.get().textures().getFirst().pixels);
            assets.update(Long.MAX_VALUE); // loads what nobody waited for
            assertEquals("no file /no.mdl", other.error());
        }
    }

    @Test
    void anotherThreadWaitsForTheOwnersFinishStep() throws Exception {
        assets.update(0); // this thread is the owner
        Asset<Texture> skin = assets.acquire(textures, "/skin.tex");
        CompletableFuture<Texture> waiting = CompletableFuture.supplyAsync(skin::get);
        updateUntil(waiting::isDone);
        assertTrue(waiting.get().uploaded);
        assertThrows(IllegalStateException.class, () -> {
            try {
                CompletableFuture.runAsync(() -> assets.update(0)).join();
            } catch (java.util.concurrent.CompletionException e) {
                throw e.getCause();
            }
        });
    }

    @Test
    void aReloadLandsWithItsDependents() throws Exception {
        Asset<Model> cow = assets.acquire(models, "/cow.mdl");
        Model before = cow.get();
        Texture oldSkin = before.textures().getFirst();
        List<String> heard = new ArrayList<>();
        assets.onReload(textures, (id, old, now) -> {
            heard.add(id);
            assertSame(oldSkin, old);
            assertFalse(old.freed, "the old value is intact while listeners run");
            assertTrue(now.uploaded);
            assertSame(now, cow.get().textures().getFirst(), "everything has landed when listeners run");
        });
        assets.onReload(models, (id, old, now) -> {
            heard.add(id);
            assertSame(before, old);
        });
        assets.onReload(models, (id, old, now) -> {
            throw new IllegalStateException("a listener's failure stays its own");
        });
        change("skin.tex", "black");
        updateUntil(() -> heard.size() == 2);
        assertEquals(List.of("/skin.tex", "/cow.mdl"), heard);
        assertEquals("black", cow.get().textures().getFirst().pixels);
        assertTrue(oldSkin.freed);
        assertEquals(new AssetRegistry.Stats(2, 2, 0, 0, 0, 1, 2), assets.stats());
    }

    @Test
    void aFailedReloadKeepsTheOldValue() throws Exception {
        Asset<Model> cow = assets.acquire(models, "/cow.mdl");
        Model before = cow.get();
        change("cow.mdl", "cow /none.tex");
        updateUntil(() -> cow.error() != null);
        assertSame(before, cow.get());
        assertTrue(cow.error().contains("texture '/none.tex' failed to load: no file /none.tex"), cow.error());

        change("skin.tex", "too big"); // the finish step refuses it
        Asset<Texture> skin = assets.acquire(textures, "/skin.tex");
        updateUntil(() -> skin.error() != null);
        assertEquals("brown", skin.get().pixels);
        assertFalse(skin.get().freed);

        write("none.tex", "white"); // the missing file appears
        assets.changed("/none.tex", AssetRegistry.Change.CREATED);
        updateUntil(() -> cow.get() != before);
        assertEquals("white", cow.get().textures().getFirst().pixels);
        assertNull(cow.error());
    }

    @Test
    void aFailedLoadSaysWhy() {
        Asset<Model> none = assets.acquire(models, "/none.mdl");
        IllegalStateException e = assertThrows(IllegalStateException.class, none::get);
        assertTrue(e.getMessage().contains("model '/none.mdl' failed to load: no file /none.mdl"), e.getMessage());
        assertInstanceOf(java.io.FileNotFoundException.class, e.getCause());
    }

    @Test
    void waitingInsideALoadIsRefused() {
        Asset<Texture> skin = assets.acquire(textures, "/skin.tex");
        AssetType<String> wrong = assets.type("wrong", load -> assets.acquire(models, "/cow.mdl").get().name());
        Asset<String> w = assets.acquire(wrong, "w");
        assertThrows(IllegalStateException.class, w::get);
        assertTrue(w.error().contains("require"), w.error());
        assertEquals("brown", skin.get().pixels);
    }

    @Test
    void typesThatNeedEachOtherAreRefused() {
        List<AssetType<String>> pair = new ArrayList<>();
        pair.add(assets.type("a", load -> load.require(pair.get(1), "x")));
        pair.add(assets.type("b", load -> load.require(pair.get(0), "x")));
        Asset<String> a = assets.acquire(pair.get(0), "x");
        assertThrows(IllegalStateException.class, a::get);
        assertTrue(a.error().contains("depend on each other"), a.error());
    }

    @Test
    void aCatalogFollowsItsFolder() throws Exception {
        write("mobs/cow.mdl", "cow");
        write("mobs/notes.txt", "x");
        AssetType<List<String>> catalog = assets.type("catalog", load -> {
            List<String> files = load.list(load.id(), ".mdl");
            load.prepare(models, files);
            List<String> names = new ArrayList<>();
            for (String f : files) names.add(load.require(models, f).name());
            return names;
        });
        Asset<List<String>> mobs = assets.acquire(catalog, "/mobs");
        assertEquals(List.of("cow"), mobs.get());
        assets.watch(dir, "/", 20);
        write("mobs/pig.mdl", "pig");
        updateUntil(() -> mobs.get().size() == 2);
        assertEquals(List.of("cow", "pig"), mobs.get());
        Files.delete(dir.resolve("mobs/cow.mdl"));
        updateUntil(() -> mobs.get().size() == 1);
        assertEquals(List.of("pig"), mobs.get());
    }

    @Test
    void closingDisposesOfEverythingAndMayComeFirst() {
        Asset<Texture> skin = assets.acquire(textures, "/skin.tex");
        Texture value = skin.get();
        assets.close();
        assertTrue(value.freed);
        skin.close();
        assertThrows(IllegalStateException.class, () -> assets.acquire(textures, "/skin.tex"));
    }

    @Test
    void aSourceTreeStandsInFrontOfTheResources(@TempDir Path packaged) throws Exception {
        Files.createDirectories(packaged.resolve("mobs"));
        Files.createDirectories(packaged.resolve("items"));
        Files.writeString(packaged.resolve("mobs/cow.mdl"), "old");
        Files.writeString(packaged.resolve("mobs/gone.mdl"), "old");
        Files.writeString(packaged.resolve("items/ax.MDL"), "ax");
        write("mobs/cow.mdl", "new");
        AssetSource source = AssetSource.overlay(dir, AssetSource.overlay(packaged,
            AssetSource.resources(p -> null, n -> null)));
        assertEquals(List.of("/mobs/cow.mdl"), source.list("mobs/", ".mdl"));
        assertEquals(List.of("/items/ax.MDL"), source.list("/items", ".mdl"));
        assertEquals("new", new String(source.open("/mobs/cow.mdl").readAllBytes(), StandardCharsets.UTF_8));
        assertEquals("ax", new String(source.open("items/ax.MDL").readAllBytes(), StandardCharsets.UTF_8));
        assertNull(source.open("/none"));
        assertEquals(List.of(), source.list("/none", ""));
    }

    @Test
    void resourcesAreListedInAJar() throws Exception {
        Path jar = dir.resolve("res.jar");
        try (var out = new java.util.jar.JarOutputStream(Files.newOutputStream(jar))) {
            for (String n : List.of("mobs/", "mobs/b.mdl", "mobs/a.mdl", "mobs/x.txt")) {
                out.putNextEntry(new java.util.zip.ZipEntry(n));
                out.closeEntry();
            }
        }
        try (var loader = new java.net.URLClassLoader(new java.net.URL[]{jar.toUri().toURL()}, null)) {
            AssetSource source = AssetSource.resources(p -> null, loader::getResource);
            List<String> expected = List.of("/mobs/a.mdl", "/mobs/b.mdl");
            assertTrue(java.util.stream.IntStream.range(0, 200).parallel().allMatch(i -> { // many loads at once
                try {
                    return source.list("/mobs", ".mdl").equals(expected);
                } catch (IOException e) {
                    throw new java.io.UncheckedIOException(e);
                }
            }));
        }
    }

    @Test
    void constantsMatchTheHeader() throws IOException {
        Path header = null;
        for (Path d = Path.of("").toAbsolutePath(); d != null && header == null; d = d.getParent()) {
            Path h = d.resolve("openmason-engine/cenda/native/kernels/include/mason/assets.h");
            if (Files.exists(h)) header = h;
        }
        assumeTrue(header != null, "assets.h is not in this checkout");
        String text = Files.readString(header);
        for (var c : java.util.Map.ofEntries(
            java.util.Map.entry("MAS_ERR_CLOSED", AssetRegistry.ERR_CLOSED),
            java.util.Map.entry("MAS_TYPE_FINISH", AssetRegistry.TYPE_FINISH),
            java.util.Map.entry("MAS_STATE_LOADED", AssetRegistry.STATE_LOADED),
            java.util.Map.entry("MAS_STATE_READY", AssetRegistry.STATE_READY),
            java.util.Map.entry("MAS_STATE_FAILED", AssetRegistry.STATE_FAILED),
            java.util.Map.entry("MAS_USE_CURRENT", AssetRegistry.USE_CURRENT),
            java.util.Map.entry("MAS_USE_STAGED", AssetRegistry.USE_STAGED),
            java.util.Map.entry("MAS_RUN_JOB", AssetRegistry.RUN_JOB),
            java.util.Map.entry("MAS_NO_VALUE", AssetRegistry.NO_VALUE),
            java.util.Map.entry("MAS_EVENT_NONE", AssetRegistry.EVENT_NONE),
            java.util.Map.entry("MAS_EVENT_READY", AssetRegistry.EVENT_READY),
            java.util.Map.entry("MAS_EVENT_FAILED", AssetRegistry.EVENT_FAILED),
            java.util.Map.entry("MAS_EVENT_FINISH", AssetRegistry.EVENT_FINISH),
            java.util.Map.entry("MAS_EVENT_COMMIT", AssetRegistry.EVENT_COMMIT),
            java.util.Map.entry("MAS_EVENT_RELOADED", AssetRegistry.EVENT_RELOADED),
            java.util.Map.entry("MAS_EVENT_RETIRE", AssetRegistry.EVENT_RETIRE),
            java.util.Map.entry("MAS_EVENT_DISPOSE", AssetRegistry.EVENT_DISPOSE),
            java.util.Map.entry("MAS_FILE_MODIFIED", AssetRegistry.Change.MODIFIED.ordinal()),
            java.util.Map.entry("MAS_FILE_CREATED", AssetRegistry.Change.CREATED.ordinal()),
            java.util.Map.entry("MAS_FILE_DELETED", AssetRegistry.Change.DELETED.ordinal())).entrySet()) {
            assertTrue(java.util.regex.Pattern.compile("\\b" + c.getKey() + "\\s*=?\\s*\\(?" + c.getValue() + "\\b")
                .matcher(text).find(), c.getKey() + " is not " + c.getValue());
        }
        assertTrue(text.contains("#define MAS_ABI_VERSION " + com.openmason.engine.abi.AssetsAbi.MAS_ABI_VERSION));
    }
}
