package com.openmason.engine.assets;

import com.openmason.engine.abi.AssetsAbi;
import com.openmason.engine.abi.AssetsAbi.mas_event;
import com.openmason.engine.abi.AssetsAbi.mas_job;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.function.BooleanSupplier;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * A registry with a second host, as a C++ library beside Java is one ({@link AssetRegistry.OtherHost}): jobs and events of its types reach
 * it, and assets of both sides depend on each other and are reloaded together. The second host here speaks the C API itself; a real one is
 * tried in Stonebreak, over {@code mason/host/assets.hpp}.
 */
@Timeout(60)
class SharedAssetRegistryTest {

    /** Its "blocks" are texts; one that says {@code @<id>} shows the Java picture of that id. */
    private final class Second implements AssetRegistry.OtherHost {
        final int blocks;
        int closed;
        final Map<Long, String> values = new ConcurrentHashMap<>(), staged = new ConcurrentHashMap<>();
        final List<Integer> events = Collections.synchronizedList(new ArrayList<>());

        Second() {
            try (Arena a = Arena.ofConfined()) {
                blocks = AssetsAbi.mas_type_add(assets.handle(), a.allocateFrom("block"), 0);
            }
        }

        @Override
        public void run(MemorySegment job) {
            long asset = mas_job.get_asset(job);
            assertEquals(blocks, mas_job.get_type(job));
            String error = null;
            try (Arena a = Arena.ofConfined()) {
                int length = AssetsAbi.mas_id(assets.handle(), asset, MemorySegment.NULL, 0);
                MemorySegment to = a.allocate(length + 1);
                AssetsAbi.mas_id(assets.handle(), asset, to, length + 1);
                String id = to.getString(0);
                AssetsAbi.mas_job_file(assets.handle(), asset, a.allocateFrom(id));
                String text = Files.readString(dir.resolve(id.substring(1)));
                if (text.startsWith("@")) text = "shows " + picture(a, asset, text.substring(1));
                (values.containsKey(asset) ? staged : values).put(asset, text);
            } catch (IOException e) {
                error = "cannot read it: " + e.getMessage();
            }
            try (Arena a = Arena.ofConfined()) {
                AssetsAbi.mas_job_end(assets.handle(), asset, error == null ? MemorySegment.NULL : a.allocateFrom(error));
            }
        }

        /** A Java asset: when its load is this thread's, Java runs it. */
        private String picture(Arena a, long asset, String id) {
            long dep = AssetsAbi.mas_job_depend(assets.handle(), asset, pictures.number(), a.allocateFrom(id));
            MemorySegment job = mas_job.allocate(a);
            int use;
            while ((use = AssetsAbi.mas_job_resolve(assets.handle(), asset, dep, job)) == AssetsAbi.MAS_RUN_JOB) {
                assertTrue(assets.run(job), "Java knows its own types");
            }
            assertTrue(use == AssetsAbi.MAS_USE_CURRENT || use == AssetsAbi.MAS_USE_STAGED);
            return dep + "";
        }

        @Override
        public void handle(MemorySegment event) {
            assertEquals(blocks, mas_event.get_type(event));
            int kind = mas_event.get_kind(event);
            events.add(kind);
            long asset = mas_event.get_asset(event);
            if (kind == AssetsAbi.MAS_EVENT_COMMIT && staged.containsKey(asset)) values.put(asset, staged.remove(asset));
        }

        @Override
        public void close() {
            closed++;
            for (long asset : values.keySet()) assertTrue(AssetsAbi.mas_state(assets.handle(), asset) >= 0, "the registry is still there");
        }

        long acquire(String id) {
            try (Arena a = Arena.ofConfined()) {
                return AssetsAbi.mas_acquire(assets.handle(), blocks, a.allocateFrom(id));
            }
        }

        String value(AssetRegistry.Required r) {
            String s = r.staged() ? staged.get(r.asset()) : null;
            return s != null ? s : values.get(r.asset());
        }
    }

    @TempDir
    Path dir;
    private AssetRegistry assets;
    private AssetType<String> pictures, icons;
    private Second second;

    @BeforeEach
    void open() throws IOException {
        assumeTrue(AssetRegistry.isAvailable(), AssetRegistry::unavailableReason);
        write("stone.block", "stone");
        write("sky.picture", "blue");
    }

    @AfterEach
    void close() {
        if (assets != null) assets.close();
    }

    private void start(int workers) {
        assets = new AssetRegistry(AssetSource.overlay(dir, AssetSource.resources(p -> null, n -> null)), workers);
        pictures = assets.type("picture", load -> new String(load.read(load.id())));
        second = new Second();
        assets.share(second);
        icons = assets.type("icon", load -> "icon of " + second.value(load.require(second.blocks, load.id())));
    }

    private void write(String name, String text) throws IOException {
        Files.writeString(dir.resolve(name), text);
    }

    private void updateUntil(BooleanSupplier done) throws InterruptedException {
        for (int i = 0; i < 4000 && !done.getAsBoolean(); i++) {
            assets.update(Long.MAX_VALUE);
            Thread.sleep(1);
        }
        assertTrue(done.getAsBoolean());
    }

    @Test
    void anAssetIsMadeFromOneOfTheOtherHostAndReloadedWithIt() throws Exception {
        for (int workers : new int[]{0, 2}) {
            write("stone.block", "stone");
            start(workers);
            try (Asset<String> icon = assets.acquire(icons, "/stone.block")) {
                assertEquals("icon of stone", icon.get());
                List<String> seen = new ArrayList<>();
                assets.onReload(icons, (id, old, now) -> seen.add(old + " -> " + now + ", block " + second.values.values()));

                write("stone.block", "granite");
                assets.changed("/stone.block", AssetRegistry.Change.MODIFIED);
                updateUntil(() -> !seen.isEmpty());
                assertEquals(List.of("icon of stone -> icon of granite, block [granite]"), seen, "both landed before anybody heard of it");
                assertTrue(second.events.containsAll(List.of(AssetsAbi.MAS_EVENT_COMMIT, AssetsAbi.MAS_EVENT_RELOADED, AssetsAbi.MAS_EVENT_RETIRE)));
            }
            assets.close();
            assets.close();
            assertEquals(1, second.closed);
        }
    }

    @Test
    void theOtherHostMakesAssetsFromJavas() throws Exception {
        for (int workers : new int[]{0, 2}) {
            write("sign.block", "@/sky.picture");
            write("sky.picture", "blue");
            start(workers);
            long sign = second.acquire("/sign.block");
            updateUntil(() -> second.values.containsKey(sign) && AssetsAbi.mas_state(assets.handle(), sign) == AssetsAbi.MAS_STATE_READY);
            assertTrue(second.values.get(sign).startsWith("shows "));
            try (Asset<String> sky = assets.acquire(pictures, "/sky.picture")) {
                assertEquals("blue", sky.get(), "Java has the value of an asset the other host asked for first");
                write("sky.picture", "red");
                assets.changed("/sky.picture", AssetRegistry.Change.MODIFIED);
                updateUntil(() -> "red".equals(sky.get()) && second.events.contains(AssetsAbi.MAS_EVENT_RETIRE));
            }
            assets.close();
        }
    }

    @Test
    void whatFailsThereFailsHere() throws Exception {
        start(1);
        try (Asset<String> icon = assets.acquire(icons, "/none.block")) {
            String why = assertThrows(IllegalStateException.class, icon::get).getMessage();
            assertTrue(why.contains("none.block") && why.contains("cannot read it"), why);
        }
    }

    @Test
    void withoutTheHostItsAssetsFailInsteadOfWaitingForever() {
        assets = new AssetRegistry(AssetSource.resources(p -> null, n -> null), 0);
        Second unknown = new Second();
        AssetType<String> uses = assets.type("uses", load -> "" + load.require(unknown.blocks, "/x"));
        try (Asset<String> a = assets.acquire(uses, "/a")) {
            assertTrue(assertThrows(IllegalStateException.class, a::get).getMessage().contains("no host of the registry"));
        }
        assertTrue(unknown.values.isEmpty());
    }
}
