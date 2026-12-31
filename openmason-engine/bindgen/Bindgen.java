import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Generates the Java side of Mason's C headers (OpenMason #222): one class for each header, with its constants, its structs'
 * layouts and a typed method for each function. Runs from source at build time ({@code java Bindgen.java <config> <out>}), so a
 * signature that changes in a header breaks what calls it in the Java build.
 *
 * <pre>
 *   java Bindgen.java bindings.txt target/generated-sources/bindings     writes the classes
 *   java Bindgen.java bindings.txt --check layouts.c                     writes C assertions of every layout, for a compiler
 *   java Bindgen.java bindings.txt --list                                prints every function's descriptor
 * </pre>
 *
 * The config, one directive a line ({@code #} starts a comment):
 * <pre>
 *   package com.openmason.engine.abi
 *   library PaintLibrary.SPEC                                   a NativeLibraryLocator.Spec: where the headers after it are built
 *                                                               into; without one the engine's library
 *   include ../cenda/native/kernels/include                     where headers are looked for, from the config's folder
 *   header mason/settings.h                                     becomes SettingsAbi
 *   known cenda/rig.h                                           read for its types, generated elsewhere
 *   critical cr_wrap_time ...                                   short calls that take no lock and call nothing back
 *   heap mrp_interp_sample ...                                  the same, and may be given Java arrays
 *   raw cn_cell mfx_collider ...                                pointers as long: for calls or callbacks where a segment each is too much
 * </pre>
 *
 * It reads the C these headers are written in: typedefs of structs, handles, numbers and functions, enums, defines and
 * prototypes. No unions, bit fields or structs by value; it stops at what it does not know, with the line.
 */
public final class Bindgen {

    // ---- What a header says -----------------------------------------------------------------------

    /** A C type as Java sees it. {@code struct} is set for a struct by value (a field), {@code function} for a callback. */
    private record Type(String layout, String java, int size, int align, Struct struct, Callback function) {
        static final Type VOID = new Type(null, "void", 0, 1, null, null);
        static final Type POINTER = new Type("ADDRESS", "MemorySegment", 8, 8, null, null);

        static Type number(String layout, String java, int size) {
            return new Type(layout, java, size, size, null, null);
        }

        boolean pointer() {
            return "ADDRESS".equals(layout);
        }
    }

    /** {@code c} is how the header writes it. */
    private record Parameter(String name, Type type, String c) {
    }

    private record Function(String name, Type result, List<Parameter> parameters, String returns) {
        String c() {
            return returns + " " + name + "(" + String.join(", ", parameters.stream().map(Parameter::c).toList()) + ")";
        }
    }

    private record Callback(String name, Type result, List<Parameter> parameters) {
    }

    private record Field(String name, Type type, long offset, List<Integer> dimensions, String c) {
        int count() {
            return dimensions.stream().reduce(1, (a, b) -> a * b);
        }
    }

    private static final class Struct {
        final String name;
        final List<Field> fields = new ArrayList<>();
        long size;
        int align = 1;

        Struct(String name) {
            this.name = name;
        }
    }

    private record Constant(String name, String java, Object value) {
    }

    private static final class Header {
        final String path;
        final List<Header> includes = new ArrayList<>();
        final Map<String, Constant> constants = new LinkedHashMap<>();
        final Map<String, Struct> structs = new LinkedHashMap<>();
        final Map<String, Callback> callbacks = new LinkedHashMap<>();
        final Map<String, Function> functions = new LinkedHashMap<>();

        Header(String path) {
            this.path = path;
        }

        /** Its {@code *_abi_version} function, or null when it shares another header's. */
        String version() {
            return functions.keySet().stream().filter(f -> f.endsWith("_abi_version")).findFirst().orElse(null);
        }

        /** The header whose version this one's functions are under: itself, or an included one with their prefix. */
        Header versioned() {
            if (functions.isEmpty() || version() != null) return this;
            String prefix = functions.keySet().iterator().next().split("_")[0] + "_";
            for (Header h : includes) {
                Header of = h.functions.isEmpty() ? h : h.versioned();
                if (of.version() != null && of.version().startsWith(prefix)) return of;
            }
            throw new IllegalArgumentException(path + ": neither it nor what it includes has a " + prefix + "abi_version");
        }

        String className() {
            String file = path.substring(path.lastIndexOf('/') + 1, path.length() - 2);
            StringBuilder out = new StringBuilder();
            for (String word : file.split("_")) out.append(Character.toUpperCase(word.charAt(0))).append(word.substring(1));
            return out.append("Abi").toString();
        }
    }

    // ---- The config ------------------------------------------------------------------------------

    private String packageName;
    private String library;
    /** The library of each header that is not in the engine's. */
    private final Map<String, String> libraries = new HashMap<>();
    private final List<Path> includes = new ArrayList<>();
    private final List<String> headers = new ArrayList<>();
    private final Set<String> critical = new LinkedHashSet<>();
    private final Set<String> heap = new LinkedHashSet<>();
    private final Set<String> raw = new LinkedHashSet<>();

    private final Map<String, Header> read = new LinkedHashMap<>();
    private final Map<String, Type> types = new HashMap<>();
    private final Map<String, Struct> structs = new HashMap<>();
    private final Map<String, Callback> callbacks = new HashMap<>();
    private final Map<String, Object> values = new HashMap<>(Map.of("INT32_MIN", Integer.MIN_VALUE, "INT32_MAX", Integer.MAX_VALUE,
            "INT64_MIN", Long.MIN_VALUE, "INT64_MAX", Long.MAX_VALUE));

    public static void main(String[] args) throws IOException {
        if (args.length < 2) throw new IllegalArgumentException("java Bindgen.java <config> <out folder> | --check <file.c> | --list");
        Bindgen gen = new Bindgen();
        gen.config(Path.of(args[0]).toAbsolutePath().normalize());
        switch (args[1]) {
            case "--check" -> Files.writeString(Path.of(args[2]), gen.check());
            case "--list" -> gen.list();
            default -> gen.write(Path.of(args[1]));
        }
    }

    private void config(Path file) throws IOException {
        int number = 0;
        for (String line : Files.readAllLines(file)) {
            number++;
            String text = line.replaceFirst("#.*", "").strip();
            if (text.isEmpty()) continue;
            String[] words = text.split("\\s+");
            List<String> rest = Arrays.asList(words).subList(1, words.length);
            switch (words[0]) {
                case "package" -> packageName = words[1];
                case "library" -> library = words[1];
                case "include" -> includes.add(file.getParent().resolve(words[1]).normalize());
                case "header" -> rest.forEach(h -> {
                    headers.add(h);
                    libraries.put(h, library);
                });
                case "known" -> rest.forEach(this::header);
                case "critical" -> critical.addAll(rest);
                case "heap" -> heap.addAll(rest);
                case "raw" -> raw.addAll(rest);
                default -> throw new IllegalArgumentException(file + ":" + number + ": unknown directive " + words[0]);
            }
        }
        headers.forEach(this::header);
        Set<String> named = new HashSet<>();
        for (String h : headers) {
            named.addAll(read.get(h).functions.keySet());
            named.addAll(read.get(h).callbacks.keySet());
        }
        for (Set<String> of : List.of(critical, heap, raw)) {
            for (String name : of) {
                if (!named.contains(name)) throw new IllegalArgumentException(file + ": no header has " + name);
            }
        }
    }

    // ---- Reading ---------------------------------------------------------------------------------

    private static final Pattern TOKEN = Pattern.compile(
            "\\s*(?:(\\d[\\w.]*(?:(?<=[eE])[+-]\\d+\\w*)?|\\.\\d\\w*)|([A-Za-z_]\\w*)|(\"(?:[^\"\\\\]|\\\\.)*\")|(<<|>>|\\S))");

    private List<String> tokens;
    private int at;
    private String where;

    private void header(String path) {
        if (read.containsKey(path)) return;
        Header header = new Header(path);
        read.put(path, header);
        String text;
        try {
            Path file = includes.stream().map(i -> i.resolve(path)).filter(Files::isRegularFile).findFirst()
                    .orElseThrow(() -> new IllegalArgumentException("no header " + path + " in " + includes));
            text = Files.readString(file);
        } catch (IOException e) {
            throw new IllegalArgumentException("cannot read " + path, e);
        }
        String code = preprocess(header, text.replace("\r", ""));
        List<String> saved = tokens;
        int savedAt = at;
        String savedWhere = where;
        tokens = tokenize(code);
        at = 0;
        where = path;
        while (at < tokens.size()) declaration(header);
        tokens = saved;
        at = savedAt;
        where = savedWhere;
    }

    /** Comments out, includes read, defines kept as constants, conditions decided (not C++, not Windows). */
    private String preprocess(Header header, String text) {
        text = text.replaceAll("(?s)/\\*.*?\\*/", " ").replaceAll("//[^\n]*", "").replaceAll("\\\\\n", " ");
        StringBuilder code = new StringBuilder();
        List<Boolean> live = new ArrayList<>();
        for (String line : text.split("\n")) {
            String l = line.strip();
            if (!l.startsWith("#")) {
                if (!live.contains(false)) code.append(line).append('\n');
                continue;
            }
            l = l.substring(1).strip();
            if (l.startsWith("ifndef")) live.add(true);
            else if (l.startsWith("if")) live.add(false); // __cplusplus, _WIN32, a build's own
            else if (l.startsWith("else")) live.set(live.size() - 1, !live.getLast());
            else if (l.startsWith("endif")) live.removeLast();
            else if (live.contains(false)) continue;
            else if (l.startsWith("include")) {
                Matcher m = Pattern.compile("include\\s+\"([^\"]+)\"").matcher(l);
                if (m.find()) {
                    header(m.group(1));
                    header.includes.add(read.get(m.group(1)));
                }
            } else if (l.startsWith("define")) {
                Matcher m = Pattern.compile("define\\s+(\\w+)(\\(?)(.*)").matcher(l);
                if (m.matches() && m.group(2).isEmpty() && !m.group(3).isBlank() && !m.group(1).endsWith("_API")) {
                    constant(header, m.group(1), tokenize(m.group(3)));
                }
            }
        }
        return code.toString();
    }

    private static List<String> tokenize(String code) {
        List<String> out = new ArrayList<>();
        Matcher m = TOKEN.matcher(code);
        int end = 0;
        while (m.find() && m.start() == end) {
            end = m.end();
            for (int g = 1; g <= 4; g++) {
                if (m.group(g) != null) out.add(m.group(g));
            }
        }
        return out;
    }

    private IllegalArgumentException stop(String why) {
        int from = Math.max(0, at - 8);
        return new IllegalArgumentException(where + ": " + why + " at: "
                + String.join(" ", tokens.subList(from, Math.min(tokens.size(), at + 8))));
    }

    private String peek() {
        return at < tokens.size() ? tokens.get(at) : "";
    }

    private String next() {
        if (at >= tokens.size()) throw stop("the header ends");
        return tokens.get(at++);
    }

    private boolean take(String token) {
        if (!peek().equals(token)) return false;
        at++;
        return true;
    }

    private void expect(String token) {
        if (!take(token)) throw stop("expected " + token);
    }

    private void declaration(Header header) {
        if (take(";")) return;
        if (take("enum")) {
            enumeration(header);
            expect(";");
            return;
        }
        if (peek().equals("struct") && tokens.get(at + 2).equals(";")) { // a forward declaration
            at += 3;
            return;
        }
        boolean typedef = take("typedef");
        if (typedef && peek().equals("enum")) {
            next();
            enumeration(header);
            types.put(next(), INT);
            expect(";");
            return;
        }
        if (peek().equals("struct") && (tokens.get(at + 1).equals("{") || tokens.get(at + 2).equals("{"))) {
            next();
            String tag = peek().equals("{") ? null : next();
            Struct struct = struct(header, tag);
            String name = typedef ? next() : tag;
            Struct named = new Struct(name);
            named.fields.addAll(struct.fields);
            named.size = struct.size;
            named.align = struct.align;
            structs.put(name, named);
            header.structs.put(name, named);
            expect(";");
            return;
        }
        int from = at;
        Type type = type();
        String returns = written(from, at);
        if (take("(")) { // typedef result (*name)(parameters)
            expect("*");
            String name = next();
            expect(")");
            Callback callback = new Callback(name, type, parameters(header, name));
            callbacks.put(name, callback);
            header.callbacks.put(name, callback);
            expect(";");
            return;
        }
        String name = next();
        if (typedef) {
            if (type != OPAQUE) types.put(name, type);
            expect(";");
            return;
        }
        header.functions.put(name, new Function(name, type, parameters(header, name), returns));
        expect(";");
    }

    private void enumeration(Header header) {
        if (!peek().equals("{")) next();
        expect("{");
        long value = 0;
        while (!take("}")) {
            String name = next();
            if (take("=")) {
                int from = at;
                int depth = 0;
                while (depth > 0 || !(peek().equals(",") || peek().equals("}"))) {
                    String t = next();
                    if (t.equals("(")) depth++;
                    if (t.equals(")")) depth--;
                }
                Object of = evaluate(tokens.subList(from, at));
                if (!(of instanceof Number n) || of instanceof Float || of instanceof Double) throw stop(name + " is no whole number");
                value = n.longValue();
            }
            Object kept = value == (int) value || value >>> 32 == 0 ? (Object) (int) value : (Object) value;
            values.put(name, kept);
            header.constants.put(name, new Constant(name, kept instanceof Integer ? "int" : "long", kept));
            value++;
            take(",");
        }
    }

    private static final Type INT = Type.number("JAVA_INT", "int", 4);
    /** A struct nobody describes: only pointers to it are possible. */
    private static final Type OPAQUE = new Type(null, "opaque", 0, 1, null, null);

    private static final Map<String, Type> NUMBERS = Map.ofEntries(
            Map.entry("int8_t", Type.number("JAVA_BYTE", "byte", 1)), Map.entry("uint8_t", Type.number("JAVA_BYTE", "byte", 1)),
            Map.entry("char", Type.number("JAVA_BYTE", "byte", 1)),
            Map.entry("int16_t", Type.number("JAVA_SHORT", "short", 2)), Map.entry("uint16_t", Type.number("JAVA_CHAR", "char", 2)),
            Map.entry("int32_t", INT), Map.entry("uint32_t", INT), Map.entry("int", INT),
            Map.entry("int64_t", Type.number("JAVA_LONG", "long", 8)), Map.entry("uint64_t", Type.number("JAVA_LONG", "long", 8)),
            Map.entry("size_t", Type.number("JAVA_LONG", "long", 8)),
            Map.entry("float", Type.number("JAVA_FLOAT", "float", 4)), Map.entry("double", Type.number("JAVA_DOUBLE", "double", 8)),
            Map.entry("void", Type.VOID));

    /** Reads a type with its stars. */
    private Type type() {
        Type of = null;
        while (true) {
            String t = peek();
            if (t.equals("const") || t.equals("extern") || t.equals("static") || t.endsWith("_API")) {
                next();
            } else if (t.equals("struct")) {
                next();
                of = named(next());
            } else if (t.equals("*")) {
                next();
                of = Type.POINTER;
            } else if (of == null) {
                of = named(next());
            } else {
                break;
            }
        }
        return of;
    }

    private Type named(String name) {
        Type number = NUMBERS.get(name);
        if (number != null) return number;
        Type alias = types.get(name);
        if (alias != null) return alias;
        Struct struct = structs.get(name);
        if (struct != null) return new Type(null, "struct", (int) struct.size, struct.align, struct, null);
        Callback callback = callbacks.get(name);
        if (callback != null) return new Type("ADDRESS", "MemorySegment", 8, 8, null, callback);
        return OPAQUE;
    }

    private List<Parameter> parameters(Header header, String owner) {
        expect("(");
        List<Parameter> out = new ArrayList<>();
        if (peek().equals("void") && tokens.get(at + 1).equals(")")) next();
        while (!take(")")) {
            int from = at;
            Type type = type();
            if (take("(")) { // a callback without a name of its own: result (*name)(parameters)
                expect("*");
                String name = next();
                expect(")");
                Callback callback = new Callback(owner + "_" + name, type, parameters(header, owner + "_" + name));
                header.callbacks.put(callback.name, callback);
                out.add(new Parameter(javaName(name), new Type("ADDRESS", "MemorySegment", 8, 8, null, callback), callback.name + " " + name));
                take(",");
                continue;
            }
            String name = peek().equals(",") || peek().equals(")") ? "p" + out.size() : next();
            while (take("[")) {
                while (!take("]")) next();
                type = Type.POINTER;
            }
            if (type.layout == null) throw stop("parameter " + name + " is no pointer or number");
            out.add(new Parameter(javaName(name), type, written(from, at)));
            take(",");
        }
        return out;
    }

    /** Tokens as a person would write them. */
    private String written(int from, int to) {
        return String.join(" ", tokens.subList(from, to)).replace(" *", "*").replace("[ ", "[").replace(" ]", "]").replace(" [", "[")
                .replaceAll("\\b\\w+_API ", "");
    }

    private Struct struct(Header header, String name) {
        Struct out = new Struct(name);
        expect("{");
        while (!take("}")) {
            int start = at;
            Type type = type();
            String c = written(start, at);
            if (take("(")) { // result (*name)(parameters)
                expect("*");
                String field = next();
                expect(")");
                Callback callback = new Callback(name + "_" + field, type, parameters(header, name + "_" + field));
                header.callbacks.put(callback.name, callback);
                field(out, field, new Type("ADDRESS", "MemorySegment", 8, 8, null, callback), List.of(), callback.name + " " + field);
                expect(";");
                continue;
            }
            do {
                Type of = type;
                while (take("*")) of = Type.POINTER;
                String field = next();
                List<Integer> dimensions = new ArrayList<>();
                while (take("[")) {
                    int from = at;
                    while (!peek().equals("]")) next();
                    dimensions.add(((Number) evaluate(tokens.subList(from, at))).intValue());
                    expect("]");
                }
                field(out, field, of, dimensions, c + (of == type ? "" : "*") + " " + field
                        + String.join("", dimensions.stream().map(d -> "[" + d + "]").toList()));
            } while (take(","));
            expect(";");
        }
        out.size = align(out.size, out.align);
        return out;
    }

    private void field(Struct struct, String name, Type type, List<Integer> dimensions, String c) {
        if (type == OPAQUE || type == Type.VOID) throw stop("field " + name + " has no size");
        long offset = align(struct.size, type.align);
        Field field = new Field(name, type, offset, dimensions, c);
        struct.fields.add(field);
        struct.size = offset + (long) type.size * field.count();
        struct.align = Math.max(struct.align, type.align);
    }

    private static long align(long offset, int align) {
        return (offset + align - 1) / align * align;
    }

    // ---- Constants -------------------------------------------------------------------------------

    private void constant(Header header, String name, List<String> expression) {
        Object value;
        try {
            value = evaluate(expression);
        } catch (IllegalArgumentException e) {
            return; // a macro for C, not a value
        }
        if (value instanceof Long l && (l == (int) (long) l || l >>> 32 == 0)) value = (int) (long) l;
        values.put(name, value);
        String java = switch (value) {
            case Integer i -> "int";
            case Long l -> "long";
            case Float f -> "float";
            case Double d -> "double";
            default -> "String";
        };
        header.constants.put(name, new Constant(name, java, value));
    }

    private Object evaluate(List<String> expression) {
        if (expression.size() == 1 && expression.getFirst().startsWith("\"")) {
            String s = expression.getFirst();
            return s.substring(1, s.length() - 1);
        }
        Expression e = new Expression(expression);
        Object value = e.binary(0);
        if (e.at != expression.size()) throw new IllegalArgumentException("no constant: " + expression);
        return value;
    }

    /** C's constant expressions over long and double (a float stays one). */
    private final class Expression {
        private static final List<List<String>> LEVELS = List.of(List.of("|"), List.of("^"), List.of("&"), List.of("<<", ">>"),
                List.of("+", "-"), List.of("*", "/", "%"));
        private final List<String> tokens;
        private int at;

        Expression(List<String> tokens) {
            this.tokens = tokens;
        }

        Object binary(int level) {
            if (level == LEVELS.size()) return unary();
            Object left = binary(level + 1);
            while (at < tokens.size() && LEVELS.get(level).contains(tokens.get(at))) {
                String op = tokens.get(at++);
                left = apply(op, left, binary(level + 1));
            }
            return left;
        }

        private Object apply(String op, Object a, Object b) {
            if (a instanceof Number x && b instanceof Number y && (real(a) || real(b))) {
                double r = switch (op) {
                    case "+" -> x.doubleValue() + y.doubleValue();
                    case "-" -> x.doubleValue() - y.doubleValue();
                    case "*" -> x.doubleValue() * y.doubleValue();
                    case "/" -> x.doubleValue() / y.doubleValue();
                    default -> throw new IllegalArgumentException(op);
                };
                return a instanceof Double || b instanceof Double ? (Object) r : (Object) (float) r;
            }
            long x = whole(a);
            long y = whole(b);
            return switch (op) {
                case "|" -> x | y;
                case "^" -> x ^ y;
                case "&" -> x & y;
                case "<<" -> x << y;
                case ">>" -> x >> y;
                case "+" -> x + y;
                case "-" -> x - y;
                case "*" -> x * y;
                case "/" -> x / y;
                default -> x % y;
            };
        }

        private static boolean real(Object o) {
            return o instanceof Float || o instanceof Double;
        }

        private static long whole(Object o) {
            if (o instanceof Integer i) return i;
            if (o instanceof Long l) return l;
            throw new IllegalArgumentException("no whole number: " + o);
        }

        private Object unary() {
            if (at >= tokens.size()) throw new IllegalArgumentException("the expression ends");
            String t = tokens.get(at++);
            switch (t) {
                case "-" -> {
                    Object v = unary();
                    if (v instanceof Float f) return -f;
                    if (v instanceof Double d) return -d;
                    return -whole(v);
                }
                case "+" -> {
                    return unary();
                }
                case "~" -> {
                    return ~whole(unary());
                }
                case "(" -> {
                    Object v = binary(0);
                    if (at >= tokens.size() || !tokens.get(at++).equals(")")) throw new IllegalArgumentException("no )");
                    return v;
                }
                default -> {
                    return Character.isDigit(t.charAt(0)) || t.charAt(0) == '.' ? number(t) : known(t);
                }
            }
        }

        private Object known(String name) {
            Object v = values.get(name);
            if (v == null) throw new IllegalArgumentException("unknown name " + name);
            return v;
        }

        private static Object number(String t) {
            boolean hex = t.startsWith("0x") || t.startsWith("0X");
            if (!hex && (t.contains(".") || t.matches(".*[eEfF].*"))) {
                return t.matches(".*[fF]") ? (Object) Float.parseFloat(t) : (Object) Double.parseDouble(t);
            }
            String digits = t.replaceAll("[uUlL]+$", "");
            return hex ? Long.parseUnsignedLong(digits.substring(2), 16) : Long.parseUnsignedLong(digits);
        }
    }

    // ---- Writing ---------------------------------------------------------------------------------

    private static final Set<String> KEYWORDS = Set.of("abstract", "assert", "boolean", "break", "byte", "case", "catch", "char",
            "class", "const", "continue", "default", "do", "double", "else", "enum", "extends", "final", "finally", "float", "for",
            "goto", "if", "implements", "import", "instanceof", "int", "interface", "long", "native", "new", "null", "package",
            "private", "protected", "public", "return", "short", "static", "strictfp", "super", "switch", "synchronized", "this",
            "throw", "throws", "transient", "try", "void", "volatile", "while", "true", "false");

    private static String javaName(String name) {
        return KEYWORDS.contains(name) ? name + "_" : name;
    }

    private void write(Path out) throws IOException {
        Path folder = out.resolve(packageName.replace('.', '/'));
        Files.createDirectories(folder);
        Set<Path> kept = new HashSet<>();
        for (String h : headers) {
            Header header = read.get(h);
            Path file = folder.resolve(header.className() + ".java");
            if (!kept.add(file)) throw new IllegalArgumentException("two headers become " + header.className());
            String text = source(header);
            // The same text keeps its time stamp, so that nothing is compiled again for it.
            if (!Files.exists(file) || !Files.readString(file).equals(text)) Files.writeString(file, text);
        }
        try (var old = Files.list(folder)) {
            for (Path file : old.toList()) {
                if (!kept.contains(file)) Files.delete(file);
            }
        }
    }

    private String source(Header h) {
        String version = h.version();
        String constant = version == null ? null : version.toUpperCase(java.util.Locale.ROOT);
        if (version != null && !h.constants.containsKey(constant)) throw new IllegalArgumentException(h.path + " has no " + constant);
        StringBuilder s = new StringBuilder(8192);
        s.append("package ").append(packageName).append(";\n\n");
        s.append("import com.openmason.engine.cenda.NativeApi;\n\n");
        s.append("import java.lang.foreign.Arena;\nimport java.lang.foreign.FunctionDescriptor;\n");
        s.append("import java.lang.foreign.MemorySegment;\nimport java.lang.foreign.ValueLayout;\n");
        s.append("import java.lang.invoke.MethodHandle;\n").append(h.callbacks.isEmpty() ? "\n" : "import java.lang.invoke.MethodHandles;\n\n");
        s.append("/** {@code ").append(h.path).append("}, which documents it. Generated by Bindgen; do not edit. */\n");
        s.append("@SuppressWarnings({\"unused\", \"java:S100\", \"java:S101\"})\n");
        s.append("public final class ").append(h.className()).append(" {\n\n");
        s.append("    private ").append(h.className()).append("() {\n    }\n\n");
        for (Constant c : h.constants.values()) {
            s.append("    public static final ").append(c.java).append(' ').append(c.name).append(" = ").append(literal(c.value))
                    .append(";\n");
        }
        if (!h.constants.isEmpty()) s.append('\n');
        if (!h.functions.isEmpty()) {
            s.append("    /** The library and its handshake: {@code require()} before the first call says why there is none. */\n");
            s.append("    public static final NativeApi API = ");
            if (version == null) {
                s.append(h.versioned().className()).append(".API;\n\n");
            } else {
                s.append("NativeApi.open(\"").append(h.path).append("\", \"").append(version).append("\", ").append(constant)
                        .append(libraries.get(h.path) == null ? "" : ", " + libraries.get(h.path)).append(");\n\n");
            }
        }
        for (Struct struct : h.structs.values()) struct(s, struct);
        for (Callback callback : h.callbacks.values()) callback(s, callback);
        for (Function f : h.functions.values()) function(s, f);
        return s.append("}\n").toString();
    }

    private static String literal(Object value) {
        return switch (value) {
            case Integer i -> i.toString();
            case Long l -> l + "L";
            case Float f -> f + "f";
            case Double d -> d.toString();
            default -> "\"" + value + "\"";
        };
    }

    /** Sizes and offsets by field, and typed access: {@code get_x(s)}, {@code get_x(s, at)} for a struct at {@code at}. */
    private static void struct(StringBuilder s, Struct struct) {
        s.append("    public static final class ").append(struct.name).append(" {\n");
        s.append("        public static final long BYTES = ").append(struct.size).append(";\n");
        s.append("        public static final long ALIGN = ").append(struct.align).append(";\n");
        for (Field f : struct.fields) {
            s.append("        /** Where {@code ").append(f.c).append("} is. */\n");
            s.append("        public static final long ").append(javaName(f.name)).append(" = ").append(f.offset).append(";\n");
        }
        s.append("\n        private ").append(struct.name).append("() {\n        }\n\n");
        s.append("        public static MemorySegment allocate(Arena arena) {\n");
        s.append("            return arena.allocate(BYTES, ALIGN);\n        }\n\n");
        s.append("        public static MemorySegment allocate(Arena arena, long count) {\n");
        s.append("            return arena.allocate(BYTES * count, ALIGN);\n        }\n");
        for (Field f : struct.fields) {
            boolean array = !f.dimensions.isEmpty();
            if (f.type.struct != null) {
                s.append("\n        public static MemorySegment ").append("slice_").append(f.name).append("(MemorySegment s, long at")
                        .append(array ? ", long i" : "").append(") {\n            return s.asSlice(at + ").append(f.offset)
                        .append(array ? " + i * " + f.type.size : "").append(", ").append(f.type.size).append(");\n        }\n");
                continue;
            }
            String layout = "ValueLayout." + f.type.layout;
            String index = array ? " + i * " + f.type.size : "";
            String extra = array ? ", long i" : "";
            String pass = array ? ", i" : "";
            s.append("\n        public static ").append(f.type.java).append(" get_").append(f.name).append("(MemorySegment s")
                    .append(extra).append(") {\n            return s.get(").append(layout).append(", ").append(f.offset)
                    .append(index).append(");\n        }\n");
            if (!array) {
                s.append("\n        public static ").append(f.type.java).append(" get_").append(f.name)
                        .append("(MemorySegment s, long at) {\n            return s.get(").append(layout).append(", at + ")
                        .append(f.offset).append(");\n        }\n");
            } else {
                s.append("\n        public static ").append(f.type.java).append(" get_").append(f.name)
                        .append("(MemorySegment s, long at").append(extra).append(") {\n            return s.get(").append(layout)
                        .append(", at + ").append(f.offset).append(index).append(");\n        }\n");
            }
            s.append("\n        public static void set_").append(f.name).append("(MemorySegment s").append(extra).append(", ")
                    .append(f.type.java).append(" value) {\n            s.set(").append(layout).append(", ").append(f.offset)
                    .append(index).append(", value);\n        }\n");
            s.append("\n        public static void set_").append(f.name).append("(MemorySegment s, long at").append(extra)
                    .append(", ").append(f.type.java).append(" value) {\n            s.set(").append(layout).append(", at + ")
                    .append(f.offset).append(index).append(", value);\n        }\n");
        }
        s.append("    }\n\n");
    }

    private Type passed(Type type, boolean asNumber) {
        return asNumber && type.pointer() ? NUMBERS.get("int64_t") : type;
    }

    private String descriptor(Type result, List<Parameter> parameters, boolean asNumber) {
        StringBuilder s = new StringBuilder(result == Type.VOID ? "FunctionDescriptor.ofVoid(" : "FunctionDescriptor.of(");
        String comma = "";
        if (result != Type.VOID) {
            s.append("ValueLayout.").append(passed(result, asNumber).layout);
            comma = ", ";
        }
        for (Parameter p : parameters) {
            s.append(comma).append("ValueLayout.").append(passed(p.type, asNumber).layout);
            comma = ", ";
        }
        return s.append(')').toString();
    }

    private String declared(List<Parameter> parameters, boolean asNumber) {
        StringBuilder s = new StringBuilder();
        for (Parameter p : parameters) {
            s.append(s.isEmpty() ? "" : ", ").append(passed(p.type, asNumber).java).append(' ').append(p.name);
        }
        return s.toString();
    }

    private void callback(StringBuilder s, Callback c) {
        String in = "    ";
        boolean asNumber = raw.contains(c.name);
        s.append(in).append("/** What the library calls. A throw ends the process: catch everything. */\n");
        s.append(in).append("@FunctionalInterface\n").append(in).append("public interface ").append(c.name).append(" {\n");
        s.append(in).append("    ").append(passed(c.result, asNumber).java).append(" call(").append(declared(c.parameters, asNumber))
                .append(");\n\n");
        s.append(in).append("    /** The function pointer, good while {@code arena} is. */\n");
        s.append(in).append("    static MemorySegment pointer(").append(c.name).append(" function, Arena arena) {\n");
        s.append(in).append("        return NativeApi.callback(MethodHandles.lookup(), ").append(c.name).append(".class, function, ")
                .append(descriptor(c.result, c.parameters, asNumber)).append(", arena);\n");
        s.append(in).append("    }\n").append(in).append("}\n\n");
    }

    private void function(StringBuilder s, Function f) {
        boolean asNumber = raw.contains(f.name);
        Type result = passed(f.result, asNumber);
        String option = heap.contains(f.name) ? ", NativeApi.HEAP" : critical.contains(f.name) ? ", NativeApi.CRITICAL" : "";
        s.append("    private static final class H_").append(f.name).append(" {\n");
        s.append("        static final MethodHandle CALL = API.function(\"").append(f.name).append("\",\n            ")
                .append(descriptor(f.result, f.parameters, asNumber)).append(option).append(");\n    }\n\n");
        s.append("    /** {@code ").append(f.c()).append("} */\n");
        s.append("    public static ").append(result.java).append(' ').append(f.name).append('(')
                .append(declared(f.parameters, asNumber)).append(") {\n        try {\n            ");
        if (result != Type.VOID) s.append("return (").append(result.java).append(") ");
        s.append("H_").append(f.name).append(".CALL.invokeExact(");
        for (int i = 0; i < f.parameters.size(); i++) s.append(i == 0 ? "" : ", ").append(f.parameters.get(i).name);
        s.append(");\n        } catch (Throwable thrown_) {\n            throw NativeApi.rethrow(thrown_);\n        }\n    }\n\n");
    }

    // ---- Checking --------------------------------------------------------------------------------

    private String check() {
        StringBuilder s = new StringBuilder("#include <stddef.h>\n");
        for (String h : headers) s.append("#include \"").append(h).append("\"\n");
        for (String h : headers) {
            for (Struct struct : read.get(h).structs.values()) {
                s.append("_Static_assert(sizeof(").append(struct.name).append(") == ").append(struct.size).append(", \"")
                        .append(struct.name).append("\");\n");
                for (Field f : struct.fields) {
                    s.append("_Static_assert(offsetof(").append(struct.name).append(", ").append(f.name).append(") == ")
                            .append(f.offset).append(", \"").append(struct.name).append('.').append(f.name).append("\");\n");
                }
            }
            for (Constant c : read.get(h).constants.values()) {
                if (c.value instanceof String) continue;
                String value = c.value instanceof Integer i ? "(int)" + (i == Integer.MIN_VALUE ? "0x80000000u" : i.toString())
                        : c.value instanceof Float f ? f + "f" : c.value instanceof Long l ? (l == Long.MIN_VALUE ? "(-9223372036854775807LL - 1)" : l + "LL") : c.value.toString();
                String name = c.value instanceof Integer ? "(int)(" + c.name + ")" : c.name;
                s.append("_Static_assert(").append(name).append(" == ").append(value).append(", \"").append(c.name).append("\");\n");
            }
        }
        return s.toString();
    }

    private void list() {
        Map<String, String> out = new TreeMap<>();
        for (String h : headers) {
            for (Function f : read.get(h).functions.values()) {
                StringBuilder s = new StringBuilder(f.result.layout == null ? "VOID" : f.result.layout);
                for (Parameter p : f.parameters) s.append(' ').append(p.type.layout);
                out.put(f.name, s.toString());
            }
        }
        out.forEach((name, types) -> System.out.println(name + " " + types));
    }
}
