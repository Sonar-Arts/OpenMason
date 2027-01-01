# Java bindings

(C# has its own generator and page: `sdk.md`.)

Every call from Java into the engine's native libraries goes through classes that are generated from the C headers when the modules are built (#222).
Nothing in Java repeats what a header says: no descriptor, no struct offset or size, no constant, no version. A signature that changes in a header breaks what
calls it in the Java build.

- **Generator**: `openmason-engine/bindgen/Bindgen.java`, one plain Java source that Maven runs at `generate-sources` (`exec-maven-plugin`). It reads the C these
  headers are written in and stops at what it does not know (unions, bit fields, structs by value).
- **What a module binds**: its `bindings.txt` (package, headers, library, options). The classes land in `target/generated-sources/bindings`, one a header:
  `mason/settings.h` is `SettingsAbi`.
- **What a class has**: the constants; `API`, the library with its version check (`available()`, `failure()`, `require()`); a method for each function; a class for each
  struct with `BYTES`, `allocate`, the offsets and `get_x` / `set_x`; an interface for each callback with `pointer(function, arena)`. Without the library a call throws why.
- **Options**, all by the C name: `critical` (short, takes no lock, never calls back into Java: a critical call that reaches a callback crashes), `heap` (the same, and Java
  arrays may be passed), `raw` (pointers as `long`, where a `MemorySegment` a call would be garbage every frame).
- **Checks**: `BindingsTest` holds every function to the built libraries and every layout and constant to the C compiler.

To add a function: put it in the header, build the library, call it. There is no Java to write.
To bind a header of your own library: a `bindings.txt` with `library <a NativeLibraryLocator.Spec>`, and the generator from the SDK (`openmason-cenda:<version>:zip:sdk`, `bindgen/`), as Stonebreak does.

## Why not jextract

Tried on `mason/settings.h` (19 functions) and `mason/lights.h` (48 functions, 15 structs) with jextract 25 (2026-12-30):

| | jextract | Bindgen |
|---|--:|--:|
| `settings.h` | 4 files, 3,753 lines | 1 file, about 520 lines |
| `lights.h` | 18 files, 10,772 lines | 1 file, about 2,450 lines |
| finds the library | the class loader's, or a hook of ours in each class | `NativeApi`: property, environment, build folder, jar |
| version check | by hand | generated |
| critical calls | no | by name |
| without the library | the class fails to load | the call throws why |
| what it needs | a 60 MB download for each platform, libclang | the JDK that builds |

Both make typed methods, and calls cost the same (6 to 8 ns, critical ones too, as with handles bound by hand).

## Where the bindings live

Decided with #222: **they stay in this repository while `engine-*` still has Java of its own on top of them** (facades such as `Rig`, `EntityWorld`, `CubeWorld`, the UI
runtime's). Moving them earlier would only carry engine code into the game's repository, and every ABI change would need both. When only bindings are left they move to
Stonebreak, generated there from the published headers, and this repository has no Java and no Maven. Everything that needs is in place: the SDK zip carries the headers
and the generator, and Stonebreak already builds the bindings of its own two libraries that way.
