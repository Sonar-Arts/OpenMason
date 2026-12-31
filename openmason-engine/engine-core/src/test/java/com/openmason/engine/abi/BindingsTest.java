package com.openmason.engine.abi;

import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.io.UncheckedIOException;
import java.lang.foreign.Arena;
import java.lang.foreign.SymbolLookup;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** What {@code bindgen/Bindgen.java} makes of the C headers, held to the built libraries and to the C compiler. */
class BindingsTest {

    private static final Path ENGINE = Path.of("").toAbsolutePath().endsWith("engine-core") ? Path.of("..") : Path.of("openmason-engine");

    @TempDir
    Path temp;

    /** A module, and where the library it binds is built. */
    private record Module(String name, String folder, String library) {
        Path file() {
            return ENGINE.resolve("cenda/build/release/native").resolve(folder).resolve(System.mapLibraryName(library));
        }
    }

    private static final List<Module> MODULES = List.of(new Module("engine-core", "kernels", "cenda_kernels"),
        new Module("engine-voxel", "kernels", "cenda_kernels"), new Module("engine-ui", "paint", "mason_paint"),
        new Module("engine-platform", "platform", "mason_platform"));

    @Test
    void everyGeneratedFunctionIsInItsLibrary() {
        assumeTrue(MODULES.stream().allMatch(m -> Files.isRegularFile(m.file())), "the libraries are not built");
        assertEquals(List.of(), MODULES.parallelStream().flatMap(m -> {
            try (Arena arena = Arena.ofConfined()) {
                SymbolLookup symbols = SymbolLookup.libraryLookup(m.file(), arena);
                List<String> functions = bindgen(m, "--list").lines().map(line -> line.split(" ")[0]).toList();
                assertTrue(functions.size() > 20, () -> m + " has " + functions);
                return functions.stream().filter(name -> symbols.find(name).isEmpty()).toList().stream();
            }
        }).toList());
    }

    @Test
    void theCompilerAgreesWithEveryLayoutAndConstant() {
        assumeTrue(runs("cc", "--version"), "no C compiler");
        MODULES.parallelStream().forEach(m -> {
            Path check = temp.resolve(m.name() + ".c");
            bindgen(m, "--check", check.toString());
            List<String> compile = new ArrayList<>(List.of("cc", "-std=c11", "-fsyntax-only"));
            for (String include : List.of("kernels", "paint", "ui", "ui_author", "platform")) {
                compile.add("-I" + ENGINE.resolve("cenda/native").resolve(include).resolve("include"));
            }
            compile.add(check.toString());
            assertEquals("", run(compile));
        });
    }

    @Test
    void aHeaderItCannotReadStopsTheBuild() throws IOException {
        Files.writeString(temp.resolve("odd.h"), "typedef struct { union { int a; float b; } u; } odd;\n");
        Files.writeString(temp.resolve("bindings.txt"), "package p\ninclude .\nheader odd.h\n");
        AssertionError stopped = assertThrows(AssertionError.class,
            () -> run(java(temp.resolve("bindings.txt").toString(), "--list")));
        assertTrue(stopped.getMessage().contains("odd.h"), stopped.getMessage());
    }

    private static String bindgen(Module module, String... arguments) {
        List<String> all = new ArrayList<>(List.of(ENGINE.resolve(module.name()).resolve("bindings.txt").toString()));
        all.addAll(List.of(arguments));
        return run(java(all.toArray(String[]::new)));
    }

    private static List<String> java(String... arguments) {
        List<String> command = new ArrayList<>(List.of(Path.of(System.getProperty("java.home"), "bin", "java").toString(),
            ENGINE.resolve("bindgen/Bindgen.java").toString()));
        command.addAll(List.of(arguments));
        return command;
    }

    private static boolean runs(String... command) {
        try {
            run(List.of(command));
            return true;
        } catch (UncheckedIOException e) {
            return false;
        }
    }

    private static String run(List<String> command) {
        try {
            Process process = new ProcessBuilder(command).redirectErrorStream(true).start();
            String out = new String(process.getInputStream().readAllBytes(), StandardCharsets.UTF_8);
            assertEquals(0, process.waitFor(), out);
            return out;
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        } catch (InterruptedException e) {
            throw new IllegalStateException(e);
        }
    }
}
