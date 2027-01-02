# The SDK

What a program outside this repository needs to use the engine, in C++ or C#, without Java (#224). It is one zip, published with the engine as
`com.openmason:openmason-cenda:<version>:zip:sdk` and attached to the GitHub release of a tag.

| Folder | What |
|---|---|
| `cmake/` | `find_package(OpenMason)`; the FastNoise2 pin for a game's own noise graphs |
| `lib/<platform>/` | the three libraries, for Windows with import libraries. Snapshots have no macOS until 2027 |
| `native/*/include/` | the C headers, which document themselves; `native/host/include/`: C++ helpers over them |
| `resources/` | the engine's shaders and textures, by the paths it asks for them (`/shaders/sky/sky.vert`) |
| `csharp/` | `OpenMason.Native`, the C# bindings, and the generator that makes them |
| `bindgen/` | the generator of the Java bindings (`bindings.md`) |

**A checkout works like the unpacked SDK**: point a build at `openmason-engine/cenda` and it uses what the release preset built there. That is how a game is developed
beside the engine; nothing has to be packed or installed.

## C++

```cmake
list(APPEND CMAKE_PREFIX_PATH <SDK, or openmason-engine/cenda>)
find_package(OpenMason CONFIG REQUIRED)            # COMPONENTS engine: for a server, which has no window
target_link_libraries(game PRIVATE OpenMason::engine OpenMason::platform)
openmason_copy_libraries(game)                     # beside the program, where Windows looks for them
```

`OpenMason_RESOURCES` lists the folders of the shaders. `samples/sdk-cpp` opens a window and draws the engine's sky.

Helpers so far, header only:

- `mason/host/settings.hpp`: settings as typed values with rules, listeners and a file.
- `mason/host/assets.hpp`: assets by type and id, loaded in the background and reloaded when their files change. Two hosts can share a registry, one of them in
  another language: their assets may depend on each other and are reloaded together. Java's side of that is `AssetRegistry.share(OtherHost)`; a library that Java loads gets the engine from
  the address `CendaKernels.engineFunction()` gives it, never by name or path, which could load a second copy (Stonebreak's `libstonebreak` does both).
- `mason/host/packet_buffer.hpp`, `packets.hpp`: the body of a packet, and the packets of a protocol by number; the same bytes and limits as Java's `PacketBuffer` and
  `PacketRegistry`. `mason/host/utf8.hpp`: text counted, cut and repaired as Java does it.
- `mason/host/net.hpp`: a server and a client over TCP and inside the process: connections with what the game attaches to them, broadcasts, batches, limits. What comes in
  goes to one thread when it asks. Both sides speak what Java's `com.openmason.engine.net` speaks over TCP; inside a process C++ encodes where Java hands over objects.
- `mason/host/replication.hpp`: what a server tells its players about the world's entities, and the client's copies of them.
- `mason/host/motion.hpp`: smooth motion between snapshots, and the correction of what a client predicted.
- `mason/host/fixed_step.hpp`: a simulation at its own rate.

The others are written when a phase of Stonebreak's port needs them (Sonar-Arts/Stonebreak#477): maths, growing buffers and owning handles (2), frame graph, shaders and
model drawing (5), UI painting (6).

**Only one engine in a process.** A library that is loaded into a process which has the engine already (a Java game's, during the port) does not link it: it takes its
functions from the loaded image. Stonebreak's `native/proofs` shows how a second copy gets in without an error.

## C#

```xml
<ProjectReference Include="$(OpenMasonSdk)/csharp/OpenMason.Native/OpenMason.Native.csproj" />
```

Each header is a static class (`mason/settings.h` is `SettingsAbi`) with its constants and a typed method for each function; its structs keep their C names. All of it is
generated from the headers when the project is built, so a signature that changes in a header breaks what calls it. Needs .NET 11.

- `SettingsAbi.Api.Require()` says why an API is missing: no library, or one of another version. A call without it throws too.
- `NativeLibraries.Folder` is where the libraries are. A C++ program that hosts .NET hands over the ones it has loaded: `NativeLibraries.Use("cenda_kernels", handle)`.
- A call costs about 4 ns and allocates nothing. `critical` in a config makes the listed ones cheaper; they must be very short, take no lock and call nothing back.
- A callback is an `[UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]` method, passed as `&Method`. No exception may leave it.
- A game's own headers: a config beside its project and `csharp/OpenMason.Bindings.targets`. The format is described in `csharp/Bindgen/Program.cs`.

`samples/sdk-csharp` calls the settings store and the lights.

## Checking it

`openmason-engine/cenda/sdk/check.sh [<SDK or zip>]` builds and runs both samples and holds the C# bindings to the C compiler, to the libraries and to the Java generator. It also
changes a signature in a copy and expects the C# build to fail. It takes seconds, and CI runs it on every platform with `--no-window`.

## Decisions (2026-12-31)

| Question | Decision |
|---|---|
| Language of the generator | C#. Whoever builds C# bindings has .NET, and nothing else will need the generator once Java is gone. `Bindgen.java` stays as it is and goes together with the Java bindings |
| OpenGL functions | A game brings its own (glad, for example). `mpl_gl_function` gives the addresses, for the game and for `cx_gl_load` |
| Maths | The engine ships a header, written in phase 2. It keeps JOML's formulas, because ports are compared with Java to the last bit |
| Without Maven | GitHub releases: a tag's has the zip, and main gets one that is replaced with each push. A game's CMake downloads it by version and checksum; the repository is public, so no token. Local development uses a checkout. To be built in phase 6 |
