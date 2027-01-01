namespace OpenMason.Bindgen;

internal enum Number { None, I8, U8, I16, U16, I32, U32, I64, U64, F32, F64, Size }

/// <summary>A C type: one of the subclasses.</summary>
internal abstract record CType
{
    public abstract int Size { get; }
    public virtual int Align => Size;
}

internal sealed record VoidType : CType
{
    public override int Size => 0;
    public override int Align => 1;
}

internal sealed record NumberType(Number Number) : CType
{
    public override int Size => Number switch
    {
        Number.I8 or Number.U8 => 1,
        Number.I16 or Number.U16 => 2,
        Number.I32 or Number.U32 or Number.F32 => 4,
        _ => 8,
    };
}

internal sealed record PointerType(CType To) : CType
{
    public override int Size => 8;
}

/// <summary>A pointer to a function.</summary>
internal sealed record FunctionType(CType Result, List<Parameter> Parameters) : CType
{
    public override int Size => 8;
}

/// <summary>A struct by its name. <c>Struct</c> is null for one nobody describes: only pointers to it are possible.</summary>
internal sealed record StructType(string Name, Struct? Struct) : CType
{
    public override int Size => Struct?.Size ?? 0;
    public override int Align => Struct?.Align ?? 1;
}

/// <summary><c>C</c>: how the header writes it.</summary>
internal sealed record Parameter(string Name, CType Type, string C);

internal sealed record Function(string Name, CType Result, List<Parameter> Parameters, string ResultC)
{
    public string C => $"{ResultC} {Name}({(Parameters.Count == 0 ? "void" : string.Join(", ", Parameters.Select(p => p.C)))})";
}

/// <summary><c>Count</c>: elements of an array, all dimensions together; 0 when it is none.</summary>
internal sealed record Field(string Name, CType Type, int Offset, int Count, string C);

internal sealed class Struct(string name)
{
    public string Name { get; } = name;
    public List<Field> Fields { get; } = [];
    public int Size { get; private set; }
    public int Align { get; private set; } = 1;

    public void Add(string name, CType type, int count, string c)
    {
        int offset = (Size + type.Align - 1) / type.Align * type.Align;
        Fields.Add(new Field(name, type, offset, count, c));
        Size = offset + type.Size * Math.Max(count, 1);
        Align = Math.Max(Align, type.Align);
    }

    public void End() => Size = (Size + Align - 1) / Align * Align;
}

/// <summary>A long, float, double or string.</summary>
internal sealed record Constant(string Name, object Value);

internal sealed class Header(string path)
{
    public string Path { get; } = path;
    public List<Header> Includes { get; } = [];
    public List<Constant> Constants { get; } = [];
    public List<Struct> Structs { get; } = [];
    /// <summary>Structs it only names: handles.</summary>
    public List<string> Opaque { get; } = [];
    public List<Function> Functions { get; } = [];

    /// <summary>Its <c>*_abi_version</c> function, or null when it shares another header's.</summary>
    public string? Version => Functions.FirstOrDefault(f => f.Name.EndsWith("_abi_version"))?.Name;

    /// <summary>The header whose version this one's functions are under: itself, or an included one with their prefix.</summary>
    public Header Versioned()
    {
        if (Functions.Count == 0 || Version != null) return this;
        string prefix = Functions[0].Name.Split('_')[0] + "_";
        foreach (Header h in Includes)
        {
            Header of = h.Functions.Count == 0 ? h : h.Versioned();
            if (of.Version?.StartsWith(prefix) == true) return of;
        }
        throw new BindgenException($"{Path}: neither it nor what it includes has a {prefix}abi_version");
    }

    public string ClassName =>
        string.Concat(System.IO.Path.GetFileNameWithoutExtension(Path).Split('_').Select(w => char.ToUpperInvariant(w[0]) + w[1..])) + "Abi";
}
