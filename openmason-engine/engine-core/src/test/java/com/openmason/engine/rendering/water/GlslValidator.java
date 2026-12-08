package com.openmason.engine.rendering.water;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.TimeUnit;

/** Runs glslangValidator (when installed) over a shader stage's text: compile errors without a GL context. */
final class GlslValidator {

    private GlslValidator() {
    }

    static boolean available() {
        try {
            Process p = new ProcessBuilder("glslangValidator", "--version").redirectErrorStream(true).start();
            p.getInputStream().readAllBytes();
            return p.waitFor(10, TimeUnit.SECONDS) && p.exitValue() == 0;
        } catch (IOException e) {
            return false;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return false;
        }
    }

    /** "" when {@code source} compiles as stage {@code stage} ("vert" / "frag"), else the validator's output. */
    static String validate(String source, String stage) throws IOException, InterruptedException {
        Path file = Files.createTempFile("openmason-water-", "." + stage);
        try {
            Files.writeString(file, source, StandardCharsets.UTF_8);
            Process p = new ProcessBuilder("glslangValidator", file.toString()).redirectErrorStream(true).start();
            String out = new String(p.getInputStream().readAllBytes(), StandardCharsets.UTF_8);
            p.waitFor(30, TimeUnit.SECONDS);
            return p.exitValue() == 0 ? "" : out;
        } finally {
            Files.deleteIfExists(file);
        }
    }
}
