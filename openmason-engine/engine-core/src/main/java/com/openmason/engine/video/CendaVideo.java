package com.openmason.engine.video;

import com.openmason.engine.abi.VideoAbi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.concurrent.locks.ReentrantReadWriteLock;

/**
 * FFM binding to the Cenda video decoder ({@code cmv_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/video.h}): MPEG-1 video in an MPEG-1 program stream,
 * decoded by pl_mpeg into RGBA8. Audio in the file is not decoded; play the soundtrack separately.
 *
 * <p>No Java fallback: when the library is missing or fails the {@code cmv_abi_version} handshake,
 * {@link #isAvailable()} is false and {@link #unavailableReason()} says why.
 */
public final class CendaVideo {

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    private static final ValueLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE = VideoAbi.API.failure();

    private CendaVideo() {
    }

    /** True when the native video decoder loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why video is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    private static String lastError() {
        try {
            MemorySegment text = VideoAbi.cmv_last_error();
            return text.reinterpret(1024).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    private static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }

    /**
     * Opens an MPEG-1 program stream from memory (the native side keeps its own copy of the bytes).
     * The whole clip is decoded once to count its frames exactly (a 17 s 1080p clip: ~0.75 s), so open
     * long clips off the frame thread.
     *
     * @throws IllegalStateException    when the decoder is unavailable ({@link #unavailableReason()})
     * @throws IllegalArgumentException when the data is rejected (message from {@code cmv_last_error})
     */
    public static Video open(byte[] mpeg) {
        if (!isAvailable()) throw new IllegalStateException(FAILURE);
        if (mpeg == null || mpeg.length == 0) throw new IllegalArgumentException("no bytes");
        MemorySegment ptr;
        int width;
        int height;
        double fps;
        double duration;
        int frameCount;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment data = arena.allocate(mpeg.length);
            MemorySegment.copy(mpeg, 0, data, ValueLayout.JAVA_BYTE, 0, mpeg.length);
            ptr = VideoAbi.cmv_open_memory(data, (long) mpeg.length);
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalArgumentException(lastError());
            MemorySegment w = arena.allocate(I32);
            MemorySegment h = arena.allocate(I32);
            MemorySegment f = arena.allocate(F64);
            MemorySegment d = arena.allocate(F64);
            MemorySegment n = arena.allocate(I32);
            int r = VideoAbi.cmv_info(ptr, w, h, f, d, n);
            if (r != 0) {
                String why = lastError();
                VideoAbi.cmv_close(ptr);
                throw new IllegalStateException("cmv_info failed: " + why);
            }
            width = w.get(I32, 0);
            height = h.get(I32, 0);
            fps = f.get(F64, 0);
            duration = d.get(F64, 0);
            frameCount = n.get(I32, 0);
        }
        return new Video(ptr, width, height, fps, duration, frameCount);
    }

    /**
     * One open clip. Decoding is for one thread at a time; {@link #close()} may come from any thread
     * and waits for a decode in flight (every call holds a read lock that close takes for writing).
     */
    public static final class Video implements AutoCloseable {

        private final MemorySegment ptr;
        private final int width;
        private final int height;
        private final double fps;
        private final double duration;
        private final int frameCount;
        private final Arena arena = Arena.ofShared();
        private final MemorySegment rgba;
        private final ReentrantReadWriteLock guard = new ReentrantReadWriteLock();
        private boolean closed;
        private long copied = -1;

        private Video(MemorySegment ptr, int width, int height, double fps, double duration, int frameCount) {
            this.ptr = ptr;
            this.width = width;
            this.height = height;
            this.fps = fps;
            this.duration = duration;
            this.frameCount = frameCount;
            this.rgba = arena.allocate((long) width * height * 4);
        }

        public int width() {
            return width;
        }

        public int height() {
            return height;
        }

        /** Frames per second. */
        public double fps() {
            return fps;
        }

        /** {@link #frameCount()} / {@link #fps()}, seconds. */
        public double duration() {
            return duration;
        }

        /** Exact number of frames (counted when the clip was opened). */
        public int frameCount() {
            return frameCount;
        }

        /**
         * Decodes the frame showing at {@code seconds} into this video's off-heap RGBA buffer and, if it
         * changed since the last call, copies it into dst (length >= width*height*4, rows width*4 bytes,
         * alpha 255). Returns the frame index; dst is untouched when it did not change. Times are clamped
         * to the clip (negative = frame 0, past the end = the last frame). Going backwards decodes from
         * the start again, so play forward.
         *
         * @return the frame index, or -1 after {@link #close()} (dst untouched)
         * @throws IllegalArgumentException when dst is too small
         * @throws IllegalStateException    when the native decoder fails
         */
        public int frameAt(double seconds, byte[] dst) {
            long bytes = (long) width * height * 4;
            if (dst == null || dst.length < bytes) {
                throw new IllegalArgumentException("destination needs " + bytes + " bytes");
            }
            guard.readLock().lock();
            try {
                if (closed) return -1;
                long index = VideoAbi.cmv_frame_at(ptr, seconds, rgba, width * 4);
                if (index < 0) {
                    copied = -1;  // the native side starts over too
                    throw new IllegalStateException("video decode failed: " + lastError());
                }
                if (index != copied) {
                    MemorySegment.copy(rgba, ValueLayout.JAVA_BYTE, 0, dst, 0, (int) bytes);
                    copied = index;
                }
                return (int) index;
            } finally {
                guard.readLock().unlock();
            }
        }

        /** Frees the decoder and the RGBA buffer. Idempotent. */
        @Override
        public void close() {
            guard.writeLock().lock();
            try {
                if (closed) return;
                closed = true;
                VideoAbi.cmv_close(ptr);
                arena.close();
            } finally {
                guard.writeLock().unlock();
            }
        }
    }
}
