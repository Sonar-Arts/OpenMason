namespace OpenMason.Bindgen;

/// <summary>A binding config, and the headers it names, read.</summary>
internal sealed class Config
{
    public string Namespace { get; } = "";
    public List<string> Usings { get; } = [];
    /// <summary>The headers to generate, in order.</summary>
    public List<Header> Headers { get; } = [];
    public HashSet<string> Critical { get; } = [];
    private readonly Dictionary<Header, string> libraries = [];

    public Config(string path)
    {
        string folder = Path.GetDirectoryName(Path.GetFullPath(path))!;
        List<string> includes = [];
        List<(string Path, string Library)> wanted = [];
        List<string> known = [];
        string? library = null;
        int number = 0;
        foreach (string line in File.ReadLines(path))
        {
            number++;
            string[] words = line.Split('#')[0].Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
            if (words.Length == 0) continue;
            if (words.Length == 1) throw new BindgenException($"{path}:{number}: {words[0]} names nothing");
            switch (words[0])
            {
                case "namespace": Namespace = words[1]; break;
                case "using": Usings.AddRange(words[1..]); break;
                case "library": library = words[1]; break;
                case "include": includes.AddRange(words[1..].Select(w => Path.GetFullPath(Path.Combine(folder, w)))); break;
                case "header":
                    if (library == null) throw new BindgenException($"{path}:{number}: a library first");
                    wanted.AddRange(words[1..].Select(w => (w, library)));
                    break;
                case "known": known.AddRange(words[1..]); break;
                case "critical": Critical.UnionWith(words[1..]); break;
                default: throw new BindgenException($"{path}:{number}: unknown directive {words[0]}");
            }
        }
        if (Namespace == "") throw new BindgenException($"{path}: no namespace");

        var reader = new HeaderReader(includes);
        foreach (string k in known) reader.Read(k);
        foreach (var (header, of) in wanted)
        {
            Header h = reader.Read(header);
            Headers.Add(h);
            libraries[h] = of;
        }
        foreach (string name in Critical)
        {
            if (!Headers.Any(h => h.Functions.Any(f => f.Name == name))) throw new BindgenException($"{path}: no header has {name}");
        }
    }

    public string Library(Header header) => libraries[header];
}

internal sealed class BindgenException(string message) : Exception(message);

internal static class Files
{
    /// <summary>The same text keeps its time stamp, so that nothing is compiled again for it.</summary>
    public static void WriteIfNew(string path, string text)
    {
        if (!File.Exists(path) || File.ReadAllText(path) != text) File.WriteAllText(path, text);
    }
}
