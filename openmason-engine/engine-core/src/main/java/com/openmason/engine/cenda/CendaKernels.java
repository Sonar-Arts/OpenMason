package com.openmason.engine.cenda;

import com.openmason.engine.abi.KernelsAbi;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.file.Path;

/**
 * FFM binding to the Cenda native kernels library ({@code libcenda_kernels.so},
 * built from {@code openmason-engine/cenda/native/kernels}): noise and zstd. Game-specific kernels belong in the game's own library (Stonebreak's worldgen
 * moved out in #386), which can reuse the discovery rules through {@link NativeLibraryLocator}.
 *
 * Fully optional: when the library is absent or fails its ABI handshake,
 * {@link #isAvailable()} is false and callers must use their pure-Java path.
 * Nodes are immutable after creation and safe to sample from any number of
 * threads concurrently.
 *
 * Library discovery order: {@code -Dcenda.kernels.path=<file>}, then the
 * {@code CENDA_KERNELS_PATH} environment variable, then known build locations
 * relative to the working directory, then the copy packaged in the jar
 * ({@code natives/<platform>/<lib>}, extracted to a per-user cache by
 * {@link NativeLibraryExtractor}) — how a shipped game finds it.
 */
public final class CendaKernels {

    private static final Logger LOGGER = LoggerFactory.getLogger(CendaKernels.class);

    private static final boolean AVAILABLE;
    private static final String SIMD_LEVEL;

    /** Class-table bit flags mirrored from cenda/kernels.h. */
    public static final int CLASS_CUBE = 1;
    public static final int CLASS_TRANSPARENT = 2;
    public static final int CLASS_OPAQUE_LIGHT = 4;

    static {
        AVAILABLE = KernelsAbi.API.available();
        SIMD_LEVEL = AVAILABLE ? KernelsAbi.ck_simd_level().reinterpret(256).getString(0) : "unavailable";
        if (AVAILABLE) LOGGER.info("Cenda native kernels loaded (SIMD: {}) from {}", SIMD_LEVEL, locateLibrary());
    }

    /**
     * Per-thread reusable native buffer for grid fills. A fresh confined Arena
     * per call costs ~150ns — measurable on small fills. Auto arenas are
     * GC-managed, so pooled worker threads never leak segments.
     */
    private static final ThreadLocal<MemorySegment> FILL_BUFFER = new ThreadLocal<>();
    private static final long MIN_BUFFER_FLOATS = 4096; // one 16x16 chunk fill x16

    private static MemorySegment fillBuffer(long floats) {
        MemorySegment segment = FILL_BUFFER.get();
        if (segment == null || segment.byteSize() < floats * Float.BYTES) {
            segment = Arena.ofAuto().allocate(ValueLayout.JAVA_FLOAT, Math.max(floats, MIN_BUFFER_FLOATS));
            FILL_BUFFER.set(segment);
        }
        return segment;
    }

    /**
     * Per-thread native scratch segments for zstd, grown on demand. Each slot is one argument of one call;
     * its contents are only valid for the duration of that downcall.
     */
    private static final int SCRATCH_SLOT_COUNT = 2;
    private static final ThreadLocal<MemorySegment[]> SCRATCH =
        ThreadLocal.withInitial(() -> new MemorySegment[SCRATCH_SLOT_COUNT]);

    private static MemorySegment scratch(int slot, long bytes) {
        MemorySegment[] slots = SCRATCH.get();
        MemorySegment segment = slots[slot];
        if (segment == null || segment.byteSize() < bytes) {
            segment = Arena.ofAuto().allocate(Math.max(bytes, 4096L), 8L);
            slots[slot] = segment;
        }
        return segment;
    }

    private static MemorySegment scratchFrom(int slot, byte[] data, int offset, int length) {
        MemorySegment segment = scratch(slot, length);
        MemorySegment.copy(data, offset, segment, ValueLayout.JAVA_BYTE, 0L, length);
        return segment;
    }

    private CendaKernels() {
    }

    static Path locateLibrary() {
        return NativeLibraryLocator.locate(EngineLibrary.SPEC);
    }

    /**
     * Where the Cenda library would be loaded from (same search as the static
     * load), for diagnostics and the other bindings sharing the library.
     */
    public static java.util.Optional<Path> libraryPath() {
        return java.util.Optional.ofNullable(locateLibrary());
    }

    /** True when the native library loaded and passed its ABI handshake. */
    public static boolean isAvailable() {
        return AVAILABLE;
    }

    /**
     * The address of a function of the engine library, for a game's own C++ library that uses the engine too ({@link NativeApi#address}).
     *
     * @throws IllegalStateException when the library is unavailable
     */
    public static MemorySegment engineFunction() {
        return KernelsAbi.API.address("ck_abi_version");
    }

    /** SIMD feature set the native library dispatches to, for diagnostics. */
    public static String simdLevel() {
        return SIMD_LEVEL;
    }

    /**
     * Creates a Simplex-fBm generator with the frequency applied inside the
     * node (DomainScale), so sampling positions are raw world coordinates.
     * Returns 0 on failure or when the library is unavailable.
     */
    public static long createSimplexFbm(int octaves, float lacunarity, float gain, float frequency) {
        if (!AVAILABLE) {
            return 0L;
        }
        MemorySegment node = KernelsAbi.ck_noise_simplex_fbm(octaves, lacunarity, gain, frequency);
        return node.address();
    }

    /**
     * Creates a generator from a FastNoise2 encoded node tree string.
     * Returns 0 on failure or when the library is unavailable.
     */
    public static long createFromEncodedTree(String encodedTree) {
        if (!AVAILABLE || encodedTree == null) {
            return 0L;
        }
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment tree = arena.allocateFrom(encodedTree);
            MemorySegment node = KernelsAbi.ck_noise_from_encoded_tree(tree);
            return node.address();
        }
    }

    /** Destroys a node created by one of the create methods. Safe on 0. */
    public static void destroy(long node) {
        if (!AVAILABLE || node == 0L) {
            return;
        }
        KernelsAbi.ck_noise_destroy(MemorySegment.ofAddress(node));
    }

    /**
     * Fills {@code out} ({@code xCount*yCount} floats, X fastest) with noise at
     * positions {@code (xOffset + i*xStep, yOffset + j*yStep)}.
     */
    public static boolean fillGrid2D(long node, float[] out,
                                     float xOffset, float yOffset,
                                     int xCount, int yCount,
                                     float xStep, float yStep,
                                     int seed) {
        if (!AVAILABLE || node == 0L || out == null || out.length < xCount * yCount) {
            return false;
        }
        MemorySegment buffer = fillBuffer((long) xCount * yCount);
        int rc = KernelsAbi.ck_gen_grid_2d(MemorySegment.ofAddress(node), buffer,
            xOffset, yOffset, xCount, yCount, xStep, yStep, seed);
        if (rc != 0) {
            return false;
        }
        MemorySegment.copy(buffer, ValueLayout.JAVA_FLOAT, 0L, out, 0, xCount * yCount);
        return true;
    }

    /**
     * Fills {@code out} ({@code xCount*yCount*zCount} floats, X fastest, then Y,
     * then Z) with noise on a uniform 3D grid.
     */
    public static boolean fillGrid3D(long node, float[] out,
                                     float xOffset, float yOffset, float zOffset,
                                     int xCount, int yCount, int zCount,
                                     float xStep, float yStep, float zStep,
                                     int seed) {
        int total = xCount * yCount * zCount;
        if (!AVAILABLE || node == 0L || out == null || out.length < total) {
            return false;
        }
        MemorySegment buffer = fillBuffer(total);
        int rc = KernelsAbi.ck_gen_grid_3d(MemorySegment.ofAddress(node), buffer,
            xOffset, yOffset, zOffset, xCount, yCount, zCount, xStep, yStep, zStep, seed);
        if (rc != 0) {
            return false;
        }
        MemorySegment.copy(buffer, ValueLayout.JAVA_FLOAT, 0L, out, 0, total);
        return true;
    }

    // ═══════════════════════ zstd codec ═══════════════════════

    /**
     * Worst-case compressed size for {@code srcLen} input bytes — size
     * caller-provided destination buffers with this before calling
     * {@link #zstdCompress(byte[], int, byte[], int)}. Mirrors
     * ZSTD_compressBound without a native call.
     */
    public static int zstdCompressBound(int srcLen) {
        return srcLen + (srcLen >> 8) + 512;
    }

    /**
     * Compresses {@code src[0..srcLen)} into the caller's reusable {@code dst}
     * buffer (size it with {@link #zstdCompressBound}). Returns the number of
     * compressed bytes written, or -1 when unavailable, on error, or when
     * {@code dst} is too small. Allocation-free: per-thread native scratch.
     */
    public static int zstdCompress(byte[] src, int srcLen, byte[] dst, int level) {
        if (!AVAILABLE || src == null || dst == null || srcLen <= 0 || srcLen > src.length) {
            return -1;
        }
        long bound = KernelsAbi.ck_zstd_bound((long) srcLen);
        if (bound <= 0) {
            return -1;
        }
        MemorySegment srcSeg = scratchFrom(0, src, 0, srcLen);
        MemorySegment dstSeg = scratch(1, bound);
        long written = KernelsAbi.ck_zstd_compress(dstSeg, bound, srcSeg, (long) srcLen, level);
        if (written <= 0 || written > dst.length) {
            return -1;
        }
        MemorySegment.copy(dstSeg, ValueLayout.JAVA_BYTE, 0L, dst, 0, (int) written);
        return (int) written;
    }

    /**
     * Decompresses {@code src[srcOff..srcOff+srcLen)} — whose original size is
     * known exactly — into the caller's reusable {@code dst} buffer. Returns
     * false when unavailable, on error, or on size mismatch. Allocation-free:
     * per-thread native scratch.
     */
    public static boolean zstdDecompress(byte[] src, int srcOff, int srcLen,
                                         byte[] dst, int expectedSize) {
        if (!AVAILABLE || src == null || dst == null || expectedSize <= 0
                || dst.length < expectedSize || srcOff < 0 || srcLen <= 0
                || srcOff + srcLen > src.length) {
            return false;
        }
        MemorySegment srcSeg = scratchFrom(0, src, srcOff, srcLen);
        MemorySegment dstSeg = scratch(1, expectedSize);
        long restored = KernelsAbi.ck_zstd_decompress(
            dstSeg, (long) expectedSize, srcSeg, (long) srcLen);
        if (restored != expectedSize) {
            return false;
        }
        MemorySegment.copy(dstSeg, ValueLayout.JAVA_BYTE, 0L, dst, 0, expectedSize);
        return true;
    }

    /**
     * Compresses with zstd. Returns null when unavailable, on error, or for
     * empty input (empty payloads are not a supported compression case).
     */
    public static byte[] zstdCompress(byte[] src, int level) {
        if (src == null) {
            return null;
        }
        byte[] dst = new byte[zstdCompressBound(src.length)];
        int written = zstdCompress(src, src.length, dst, level);
        if (written < 0) {
            return null;
        }
        return java.util.Arrays.copyOf(dst, written);
    }

    /**
     * Decompresses zstd data whose original size is known exactly.
     * Returns null when unavailable, on error, or on size mismatch.
     */
    public static byte[] zstdDecompress(byte[] src, int expectedSize) {
        if (src == null || expectedSize <= 0) {
            return null;
        }
        byte[] out = new byte[expectedSize];
        if (!zstdDecompress(src, 0, src.length, out, expectedSize)) {
            return null;
        }
        return out;
    }
}
