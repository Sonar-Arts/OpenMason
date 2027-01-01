using System.Globalization;
using System.Text;

namespace OpenMason.Bindgen;

/// <summary>What holds the generator to the C compiler, to the libraries and to the Java generator.</summary>
internal static class Checks
{
    public static string Assertions(Config config)
    {
        var s = new StringBuilder("#include <stddef.h>\n");
        foreach (Header h in config.Headers) s.Append($"#include \"{h.Path}\"\n");
        foreach (Header h in config.Headers)
        {
            foreach (Struct of in h.Structs)
            {
                s.Append($"_Static_assert(sizeof({of.Name}) == {of.Size}, \"{of.Name}\");\n");
                foreach (Field f in of.Fields)
                {
                    s.Append($"_Static_assert(offsetof({of.Name}, {f.Name}) == {f.Offset}, \"{of.Name}.{f.Name}\");\n");
                    // Offsets alone would let a float pass for an int.
                    string element = $"((({of.Name}*)0)->{f.Name}{(f.Count > 0 ? "[0]" : "")})";
                    if (f.Count == 0 || !f.C.Contains("][")) Kind(s, element, f.Type, f.C, $"{of.Name}.{f.Name}");
                }
            }
            foreach (Constant c in h.Constants)
            {
                if (c.Value is string) continue;
                string value = c.Value switch
                {
                    long.MinValue => "(-9223372036854775807LL - 1)",
                    long l => l + "LL",
                    float f => (f.ToString("R", CultureInfo.InvariantCulture) is var t && t.AsSpan().IndexOfAny('.', 'E') < 0 ? t + ".0" : t) + "f",
                    double d => d.ToString("R", CultureInfo.InvariantCulture),
                    _ => throw new InvalidOperationException(),
                };
                s.Append($"_Static_assert({c.Name} == {value}, \"{c.Name}\");\n");
                if (c.Value is not long) s.Append($"_Static_assert(_Generic({c.Name}, {(c.Value is float ? "float" : "double")}: 1, default: 0), \"type of {c.Name}\");\n");
            }
            foreach (Function f in h.Functions)
            {
                // A pointer of the type that was read must take the function: result, number and order of the parameters.
                s.Append($"static {f.ResultC} (*const check_{f.Name})({(f.Parameters.Count == 0 ? "void" : string.Join(", ", f.Parameters.Select(p => p.C)))}) = {f.Name};\n");
            }
        }
        s.Append("const void* checks[] = {");
        foreach (Function f in config.Headers.SelectMany(h => h.Functions)) s.Append($"(const void*)&check_{f.Name},");
        return s.Append("0};\n").ToString();
    }

    private static string CName(Number n) => n switch
    {
        Number.I8 => "int8_t", Number.U8 => "uint8_t", Number.I16 => "int16_t", Number.U16 => "uint16_t", Number.I32 => "int32_t",
        Number.U32 => "uint32_t", Number.I64 => "int64_t", Number.U64 => "uint64_t", Number.F32 => "float", Number.F64 => "double", _ => "size_t",
    };

    private static void Kind(StringBuilder s, string expression, CType type, string c, string what)
    {
        if (type is not NumberType n) return;
        string name = c.StartsWith("char ") ? "char" : CName(n.Number);
        s.Append($"_Static_assert(_Generic({expression}, {name}: 1, default: 0), \"type of {what}\");\n");
    }

    /// <summary>One line a function, sorted: its name, then what it returns and takes.</summary>
    public static string List(Config config)
    {
        var lines = config.Headers.SelectMany(h => h.Functions)
            .Select(f => f.Name + " " + string.Join(' ', f.Parameters.Select(p => p.Type).Prepend(f.Result).Select(Kind)))
            .Order(StringComparer.Ordinal);
        return string.Concat(lines.Select(l => l + "\n"));

        static string Kind(CType type) => type switch
        {
            VoidType => "void",
            NumberType n => n.Number switch { Number.F32 => "f32", Number.F64 => "f64", Number.U16 => "u16", _ => "i" + 8 * n.Size },
            _ => "ptr",
        };
    }
}
