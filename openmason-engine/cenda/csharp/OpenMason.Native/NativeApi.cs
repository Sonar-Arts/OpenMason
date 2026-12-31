using System.Runtime.InteropServices;

namespace OpenMason.Native;

/// <summary>
/// Where the native libraries come from. In a C++ program that hosts .NET the engine is loaded already, and a second copy would load
/// without anyone noticing: such a host hands its handles over with <see cref="Use"/>. Elsewhere a library is opened from
/// <see cref="Folder"/>, or else by name where the system and .NET look.
/// </summary>
public static class NativeLibraries
{
    private static readonly Lock Gate = new();
    private static readonly Dictionary<string, nint> Loaded = [];

    /// <summary>The folder the libraries are in; null: found by name. Set it before the first call.</summary>
    public static string? Folder { get; set; }

    /// <summary>
    /// Takes a library this process has loaded, before the first call into it.
    /// </summary>
    /// <param name="library">without lib and ending: "cenda_kernels"</param>
    /// <param name="handle">what dlopen or LoadLibrary returned</param>
    public static void Use(string library, nint handle)
    {
        ArgumentOutOfRangeException.ThrowIfZero(handle);
        lock (Gate)
        {
            if (Loaded.TryGetValue(library, out nint before) && before != handle)
            {
                throw new InvalidOperationException($"{library} is in use already, from another handle");
            }
            Loaded[library] = handle;
        }
    }

    /// <summary>The library's handle, opened if it has to be.</summary>
    /// <exception cref="DllNotFoundException">it is not where it was looked for</exception>
    public static nint Get(string library)
    {
        lock (Gate)
        {
            if (Loaded.TryGetValue(library, out nint handle)) return handle;
            handle = Folder == null
                ? NativeLibrary.Load(library, typeof(NativeLibraries).Assembly, null)
                : NativeLibrary.Load(Path.GetFullPath(Path.Combine(Folder, FileName(library))));
            Loaded[library] = handle;
            return handle;
        }
    }

    private static string FileName(string library) =>
        OperatingSystem.IsWindows() ? library + ".dll" : OperatingSystem.IsMacOS() ? $"lib{library}.dylib" : $"lib{library}.so";
}

/// <summary>
/// One native API: finds its library, checks the version its header had when the binding was generated, and resolves its functions.
/// Each generated class has one. Without the library, or with another version of it, a call throws a
/// <see cref="TypeInitializationException"/> around what <see cref="Require"/> throws.
/// </summary>
public sealed unsafe class NativeApi
{
    private readonly string what;
    private readonly nint library;

    private NativeApi(string what, nint library, string? failure) => (this.what, this.library, Failure) = (what, library, failure);

    /// <summary>For the generated classes.</summary>
    public static NativeApi Open(string header, string library, string versionFunction, int expected)
    {
        try
        {
            nint handle = NativeLibraries.Get(library);
            if (!NativeLibrary.TryGetExport(handle, versionFunction, out nint version))
            {
                return new NativeApi(header, 0, $"{header}: {library} has no {versionFunction}");
            }
            int have = ((delegate* unmanaged[Cdecl]<int>)version)();
            return have == expected
                ? new NativeApi(header, handle, null)
                : new NativeApi(header, 0, $"{header}: {library} has version {have} of it, this program was built for {expected}");
        }
        catch (Exception e) when (e is DllNotFoundException or BadImageFormatException)
        {
            return new NativeApi(header, 0, $"{header}: {e.Message}");
        }
    }

    public bool Available => Failure == null;

    /// <summary>Why it is unavailable, or null.</summary>
    public string? Failure { get; }

    /// <exception cref="InvalidOperationException">it is unavailable; says why</exception>
    public void Require()
    {
        if (Failure != null) throw new InvalidOperationException(Failure);
    }

    /// <summary>The address of a function. For the generated classes.</summary>
    public void* Function(string name)
    {
        Require();
        return NativeLibrary.TryGetExport(library, name, out nint address)
            ? (void*)address
            : throw new InvalidOperationException($"{what}: the library has no {name}");
    }

    /// <summary>A zero-terminated text the library returned, or null.</summary>
    public static string? Text(byte* text) => Marshal.PtrToStringUTF8((nint)text);
}
