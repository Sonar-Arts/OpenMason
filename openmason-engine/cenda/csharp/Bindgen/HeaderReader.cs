using System.Text;
using System.Text.RegularExpressions;

namespace OpenMason.Bindgen;

/// <summary>
/// Reads the C that Mason's headers are written in: typedefs of structs, handles, numbers and functions, enums, defines and
/// prototypes. No unions, bit fields or structs by value; it stops at what it does not know, with the place.
/// </summary>
internal sealed partial class HeaderReader(List<string> includes)
{
    private static readonly CType Void = new VoidType();
    private static readonly Dictionary<string, CType> Numbers = new()
    {
        ["int8_t"] = new NumberType(Number.I8), ["uint8_t"] = new NumberType(Number.U8), ["char"] = new NumberType(Number.U8),
        ["int16_t"] = new NumberType(Number.I16), ["uint16_t"] = new NumberType(Number.U16),
        ["int32_t"] = new NumberType(Number.I32), ["int"] = new NumberType(Number.I32), ["uint32_t"] = new NumberType(Number.U32),
        ["int64_t"] = new NumberType(Number.I64), ["uint64_t"] = new NumberType(Number.U64), ["size_t"] = new NumberType(Number.Size),
        ["float"] = new NumberType(Number.F32), ["double"] = new NumberType(Number.F64), ["void"] = Void,
    };

    private readonly Dictionary<string, Header> read = [];
    private readonly Dictionary<string, CType> types = new(Numbers);
    private readonly Dictionary<string, Struct> structs = [];
    private readonly HashSet<string> named = []; // structs met by name only, each once
    private readonly Dictionary<string, object> values = new()
    {
        ["INT32_MIN"] = (long)int.MinValue, ["INT32_MAX"] = (long)int.MaxValue, ["INT64_MIN"] = long.MinValue, ["INT64_MAX"] = long.MaxValue,
    };

    private List<string> tokens = [];
    private int at;
    private Header header = null!;

    public Header Read(string path)
    {
        if (read.TryGetValue(path, out Header? done)) return done;
        string file = includes.Select(i => Path.Combine(i, path)).FirstOrDefault(File.Exists)
            ?? throw new BindgenException($"no header {path} in {string.Join(", ", includes)}");
        var mine = new Header(path);
        read[path] = mine;
        string code = Preprocess(mine, File.ReadAllText(file).Replace("\r", ""));
        var outer = (tokens, at, header);
        (tokens, at, header) = (Tokenize(code), 0, mine);
        while (at < tokens.Count) Declaration();
        (tokens, at, header) = outer;
        return mine;
    }

    /// <summary>Comments out, includes read, defines kept as constants, conditions decided (not C++, not Windows).</summary>
    private string Preprocess(Header mine, string text)
    {
        text = Comment().Replace(text, " ").Replace("\\\n", " ");
        var code = new StringBuilder();
        var live = new Stack<bool>();
        foreach (string line in text.Split('\n'))
        {
            string l = line.Trim();
            if (!l.StartsWith('#'))
            {
                if (!live.Contains(false)) code.Append(line).Append('\n');
                continue;
            }
            l = l[1..].Trim();
            if (l.StartsWith("ifndef")) live.Push(true);
            else if (l.StartsWith("if")) live.Push(false); // __cplusplus, _WIN32, a build's own
            else if (l.StartsWith("else")) live.Push(!live.Pop());
            else if (l.StartsWith("endif")) live.Pop();
            else if (live.Contains(false)) continue;
            else if (Include().Match(l) is { Success: true } include) mine.Includes.Add(Read(include.Groups[1].Value));
            else if (Define().Match(l) is { Success: true } define && define.Groups[2].Length == 0 && !string.IsNullOrWhiteSpace(define.Groups[3].Value)
                     && !define.Groups[1].Value.EndsWith("_API"))
            {
                // What is no value is a macro for C.
                if (Expression.TryEvaluate(Tokenize(define.Groups[3].Value), values, out object? value))
                {
                    values[define.Groups[1].Value] = value;
                    mine.Constants.Add(new Constant(define.Groups[1].Value, value));
                }
            }
        }
        return code.ToString();
    }

    private static List<string> Tokenize(string code) => [.. Token().Matches(code).Select(m => m.Value)];

    // ---- Tokens ----------------------------------------------------------------------------------------------------------------

    private BindgenException Stop(string why) =>
        new($"{header.Path}: {why} at: {string.Join(' ', tokens.Skip(Math.Max(0, at - 8)).Take(16))}");

    private string Peek(int ahead = 0) => at + ahead < tokens.Count ? tokens[at + ahead] : "";

    private string Next() => at < tokens.Count ? tokens[at++] : throw Stop("the header ends");

    private bool Take(string token)
    {
        if (Peek() != token) return false;
        at++;
        return true;
    }

    private void Expect(string token)
    {
        if (!Take(token)) throw Stop($"expected {token}");
    }

    private string Name()
    {
        string name = Next();
        return char.IsLetter(name[0]) || name[0] == '_' ? name : throw Stop("expected a name");
    }

    /// <summary>Tokens as a person would write them.</summary>
    private string Written(int from, int to) =>
        Api().Replace(string.Join(' ', tokens.GetRange(from, to - from)), "").Replace(" *", "*").Replace("[ ", "[").Replace(" ]", "]").Replace(" [", "[");

    // ---- Declarations ------------------------------------------------------------------------------------------------------------

    private void Declaration()
    {
        if (Take(";")) return;
        if (Take("extern") && Peek().StartsWith('"')) throw Stop("a linkage block outside #ifdef __cplusplus");
        bool typedef = Take("typedef");
        if (Take("enum"))
        {
            if (Peek() != "{") Name();
            Enumeration();
            if (typedef) types[Name()] = Numbers["int32_t"];
            Expect(";");
            return;
        }
        if (Peek() == "struct" && Peek(2) == ";" && !typedef)
        {
            Next();
            Opaque(Name());
            Expect(";");
            return;
        }
        if (Peek() == "struct" && (Peek(1) == "{" || Peek(2) == "{"))
        {
            Next();
            string? tag = Peek() == "{" ? null : Name();
            // The name comes last, but the fields may point to the struct itself.
            int open = at;
            for (int depth = 0; ;)
            {
                string t = Next();
                if (t == "{") depth++;
                if (t == "}" && --depth == 0) break;
            }
            string name = typedef ? Name() : tag ?? throw Stop("a struct without a name");
            int end = at;
            at = open;
            StructBody(name);
            at = end;
            Expect(";");
            return;
        }
        int from = at;
        CType type = Type();
        string written = Written(from, at);
        if (Take("(")) // typedef result (*name)(parameters)
        {
            Expect("*");
            string name = Name();
            Expect(")");
            types[name] = new FunctionType(type, Parameters());
            Expect(";");
            return;
        }
        string of = Name();
        if (typedef)
        {
            // typedef struct a a; names a handle, or a struct described elsewhere.
            if (type is StructType s && s.Name == of) Opaque(of);
            else types[of] = type;
            Expect(";");
            return;
        }
        if (type is StructType) throw Stop($"{of} returns a struct by value");
        header.Functions.Add(new Function(of, type, Parameters(), written));
        Expect(";");
    }

    private void Opaque(string name)
    {
        if (named.Add(name)) header.Opaque.Add(name);
    }

    private void Enumeration()
    {
        Expect("{");
        long value = 0;
        while (!Take("}"))
        {
            string name = Name();
            if (Take("="))
            {
                int from = at;
                for (int depth = 0; depth > 0 || Peek() is not ("," or "}");)
                {
                    string t = Next();
                    if (t == "(") depth++;
                    if (t == ")") depth--;
                }
                if (!Expression.TryEvaluate(tokens.GetRange(from, at - from), values, out object? of) || of is not long whole)
                {
                    throw Stop($"{name} is no whole number");
                }
                value = whole;
            }
            values[name] = value;
            header.Constants.Add(new Constant(name, value));
            value++;
            Take(",");
        }
    }

    /// <summary>Reads a type with its stars.</summary>
    private CType Type()
    {
        CType? of = null;
        while (true)
        {
            string t = Peek();
            if (t is "const" or "extern" or "static" || t.EndsWith("_API")) Next();
            else if (t == "union") throw Stop("a union");
            else if (t == "*" && of != null)
            {
                Next();
                of = new PointerType(of);
            }
            else if (of != null) return of;
            else if (Take("struct")) of = new StructType(Name(), null);
            else
            {
                string name = Name();
                // Whether a struct is described is looked up when all is read: the description may come later.
                of = types.TryGetValue(name, out CType? known) ? known : new StructType(name, structs.GetValueOrDefault(name));
            }
        }
    }

    private List<Parameter> Parameters()
    {
        Expect("(");
        List<Parameter> all = [];
        if (Peek() == "void" && Peek(1) == ")") Next();
        while (!Take(")"))
        {
            int from = at;
            CType type = Type();
            string name;
            if (Take("(")) // a callback: result (*name)(parameters)
            {
                Expect("*");
                name = Name();
                Expect(")");
                type = new FunctionType(type, Parameters());
            }
            else
            {
                name = Peek() is "," or ")" or "[" ? "p" + all.Count : Name();
                if (Peek() == "[") type = new PointerType(type);
                while (Take("["))
                {
                    while (!Take("]")) Next();
                }
            }
            if (type is VoidType or StructType) throw Stop($"parameter {name} is no pointer or number");
            all.Add(new Parameter(name, type, Written(from, at)));
            if (Peek() != ")") Expect(",");
        }
        return all;
    }

    private void StructBody(string name)
    {
        if (structs.ContainsKey(name)) throw Stop($"{name} is described twice");
        var body = new Struct(name);
        Expect("{");
        while (!Take("}"))
        {
            int from = at;
            CType type = Type();
            string written = Written(from, at);
            if (Take("(")) // result (*name)(parameters)
            {
                Expect("*");
                string field = Name();
                Expect(")");
                CType function = new FunctionType(type, Parameters());
                body.Add(field, function, 0, Written(from, at));
                Expect(";");
                continue;
            }
            do
            {
                CType of = type;
                int start = at;
                while (Take("*")) of = new PointerType(of);
                string field = Name();
                int count = 0;
                while (Take("["))
                {
                    int size = at;
                    while (Peek() != "]") Next();
                    if (!Expression.TryEvaluate(tokens.GetRange(size, at - size), values, out object? n) || n is not (long and > 0)) throw Stop($"the size of {field}");
                    count = Math.Max(count, 1) * (int)(long)n;
                    Expect("]");
                }
                if (of is VoidType or StructType { Struct: null }) throw Stop($"field {field} has no size");
                body.Add(field, of, count, (written + " " + Written(start, at)).Replace(" *", "*"));
            } while (Take(","));
            Expect(";");
        }
        body.End();
        structs[name] = body;
        named.Add(name);
        // One that was a handle until here is none.
        foreach (Header h in read.Values) h.Opaque.Remove(name);
        header.Structs.Add(body);
    }

    [GeneratedRegex(@"/\*.*?\*/|//[^\n]*", RegexOptions.Singleline)] private static partial Regex Comment();
    [GeneratedRegex(@"\d[\w.]*(?:(?<=[eE])[+-]\d+\w*)?|\.\d\w*|[A-Za-z_]\w*|""(?:[^""\\]|\\.)*""|<<|>>|\S")] private static partial Regex Token();
    [GeneratedRegex(@"^include\s+""([^""]+)""")] private static partial Regex Include();
    [GeneratedRegex(@"^define\s+(\w+)(\(?)(.*)$")] private static partial Regex Define();
    [GeneratedRegex(@"\b\w+_API ")] private static partial Regex Api();
}
