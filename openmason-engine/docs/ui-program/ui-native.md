# Native UI runtime (OpenMason #5)

The UI document runtime in C++, used by the game and the editor through one Java façade. It replaces the Java
implementation behind `engine.ui.runtime`, `ui.script` and the runtime half of `ui.data` / `ui.l10n`. Behaviour is
defined by the existing specs in this folder; this file only says how the native side is cut.

## 1. Rules

- **Parity, not redesign.** The Java runtime is the reference until it is deleted. Every rule is ported from its
  source, never tuned until a picture matches. All `*DocumentGateTest`s and frozen captures stay at 0 px.
- **Port behaviour, not classes.** One implementation per rule, plain structs and functions, no interface with a
  single implementation, no option nobody sets.
- **One codec.** Everything structured that crosses the boundary uses the CL value encoding (`cenda/lua_host.h`),
  which Lua already speaks. There is no second wire format.
- **Coarse calls.** Per frame: one `frame`, one `layout`, one `prepare`, one `paint`. Element getters exist for
  hosts and tests; the runtime itself never crosses the boundary per element.
- Java strings are UTF-16 and text indices in the public API count UTF-16 units. The text model keeps that.

## 2. What is native, what stays Java

| Native (`cenda/native/ui`, in `libmason_paint`) | Java |
| --- | --- |
| document model, tree, components, cascade | format codecs, validation, upgrades (the editor's) |
| Yoga layout, placement, hits, dirty regions | asset resolution (`UiDocumentSource`, answered on request) |
| animation, state machines, clocks | the graph compiler (its output, Lua, runs natively) |
| input, focus, drag, text editing | host data and actions (`UiHost`, `DataCell`, contracts) |
| bindings, scopes, drafts, lists | draw providers and theme painters (on the Mason canvas) |
| Lua host and `ui` API, l10n, accessibility | the façade classes hosts and tests use |
| painting | |

The UI runtime needs Skia (text measuring, paint), Lua and Yoga; nothing else in the engine does. So Lua and Yoga
move out of `libcenda_kernels` into `libmason_paint`, the library only painting hosts load.

## 3. One Skia: the Mason canvas (done 2026-12-26)

The engine's UI and all of the game's UI code draw through `engine.ui.paint`, a thin API over `libmason_paint`
(`mason/paint.h`, ABI 2). Skija is gone from engine-ui and from the game; it stays in the editor's own widget kit
(Mortar: SVG, paragraphs) and as the test reference of `CanvasParityTest`.

- It keeps the shape of the Skija calls that were in use (`Canvas`, `Paint`, `Font`, `Image`, ...), and only those.
- A canvas is IMMEDIATE: one FFM call per draw, as Skija made one JNI call. Measured in game with the inventory open:
  no difference beyond noise (4.35 -> 4.30 ms a frame, +-0.19).
- A `Paint` is a plain Java value copied into each call; nothing to free. So a filter or shader set on a paint must
  stay open for as long as the paint is used (Skija's paints kept their own reference). A closed one throws.
- Long-lived objects are `NativeObject`s: refcounted natively, a cleaner as backstop.

Parity traps found on the way:

- Skija's `Paint.reset()` left anti-aliasing OFF, a new paint has it on.
- Decode layers with `Image.decode` (the codec, exact for unpremultiplied output). Reading a deferred image back goes
  through premultiplied and moves translucent pixels by a level.
- Radial gradients interpolate premultiplied, as every baseline was painted.

Proof: `CanvasParityTest` (every call against Skija, raster, 0 px), `MasonPaintGlTest` (GL, 0 px, opt in), every
`*DocumentGateTest`, the visual fixtures and the game's GL suites.

## 4. Order of work

1. **Canvas** (section 3). DONE.
2. **Core** (section 5). DONE: values, document, cascade, tree, layout, placement, hits.
3. In parallel on the core: animation; input and text; data and bindings; l10n and accessibility; painting.
4. **Scripting** on top of all of them.
5. `mason/ui.h` + the Java facade. The existing Java tests run unchanged against it: they are the parity proof.
6. Game and editor on the facade, all gates, budgets; then the Java runtime goes.

While both exist, differential tests run one document through both and compare styles, rects, hits and pixels.

## 5. The native sources (`cenda/native/ui`)

| File | What |
| --- | --- |
| `include/mason/ui.h`, `src/abi.cpp`, `src/session.hpp` | the C ABI (`mui_*`), one `Session` per instance |
| `src/value.*` | the one structured value and its CL encoding |
| `src/document.*` | immutable documents, read from what the Java codecs write |
| `src/style.*` | properties, selectors, compiled sheets, the cascade |
| `src/instance.hpp`, `src/tree.cpp` | elements and their layers, components, overrides, slots, tree edits, restyling |
| `src/layout.cpp`, `src/geometry.hpp` | Yoga, placement, paint order, hits |

**Proof.** `ui.fidelity.NativeTwin` opens one document in both runtimes, drives both with the same random changes and
compares every element's classes, style, variables, layout, rects, bounds and scroll range, all findings and a grid of
hits after each step. `NativeTwinTest` runs it over the engine's documents, the game's `NativeTwinScreensTest` over all
29 shipped screens at three sizes: no difference (2026-12-26). It is deleted together with the Java runtime.
