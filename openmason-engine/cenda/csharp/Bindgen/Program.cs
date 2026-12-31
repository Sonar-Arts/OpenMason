// Generates the C# side of Mason's C headers (OpenMason #224): for each header a static class with its constants and a typed method
// for each function, and its structs. OpenMason.Bindings.targets runs it before every C# build that binds headers, so a signature
// that changes in a header breaks what calls it there.
//
//   Bindgen bindings.txt <folder>           writes the classes
//   Bindgen bindings.txt --check check.c    writes C assertions of every layout, constant and signature, for a compiler
//   Bindgen bindings.txt --list             prints every function with the sizes of what it returns and takes
//
// The config, one directive a line (# starts a comment):
//   namespace OpenMason.Native
//   using OpenMason.Native               another namespace whose types the headers use
//   library cenda_kernels                the library the headers after it are built into, without lib and .so
//   include ../../native/kernels/include where headers are looked for, from the config's folder
//   header mason/settings.h              becomes SettingsAbi
//   known cenda/rig.h                    read for its types, generated elsewhere
//   critical cr_wrap_time ...            calls of well under a microsecond that take no lock and call nothing back: they do
//                                        not let the garbage collector in, which makes them cheaper
//
// It does what bindgen/Bindgen.java does for Java, which goes together with the Java bindings; until then sdk/check.sh holds the
// two to the same reading of the headers.

using OpenMason.Bindgen;

if (args.Length is < 2 or > 3)
{
    Console.Error.WriteLine("Bindgen <config> <out folder> | --check <file.c> | --list");
    return 2;
}
try
{
    var config = new Config(args[0]);
    switch (args[1])
    {
        case "--check": Files.WriteIfNew(args[2], Checks.Assertions(config)); break;
        case "--list": Console.Write(Checks.List(config)); break;
        default: new CSharpWriter(config).Write(args[1]); break;
    }
    return 0;
}
catch (Exception e) when (e is BindgenException or IOException)
{
    // In the form that makes it an error of the build.
    Console.Error.WriteLine($"Bindgen : error MASON001: {e.Message}");
    return 1;
}
