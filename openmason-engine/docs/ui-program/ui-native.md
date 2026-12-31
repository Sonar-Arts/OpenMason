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
- **Coarse calls.** Per frame: one `mui_frame`, one `mui_layout`, one `mui_prepare`, one `mui_paint`. Everything else is
  a named operation (`mui_call`) for hosts, tools and tests; the runtime itself never crosses the boundary per element.
- Java strings are UTF-16 and text indices in the public API count UTF-16 units. The text model keeps that.

## 2. What is native, what stays Java

| Native (`cenda/native/{ui,ui_author,ui_host,paint}`, in `libmason_paint`) | Java (`engine-ui`) |
| --- | --- |
| documents: reading, export, resolution of their assets, activation checks (section 6) | where a game's files are read (`UiContent`) |
| tree, components, cascade, Yoga layout, placement, hits, dirty regions | handles: `UiDocument`, `UiDocumentView`, `UiElement` |
| animation, state machines, clocks, input, focus, drag, text editing | raw input into `UiInputRouter` |
| host data, bindings, scopes, drafts, lists (`mason/ui_data.h`) | what a game registers there and its action handlers |
| Lua, the `ui` API, graphs and their compiler, graph debugging, l10n, accessibility | sounds, navigation, closing (`UiScriptServices`) |
| measuring, pictures, sprites, fonts, painting | draw providers and theme painters (on the Mason canvas) |

## 3. One Skia: the Mason canvas (done 2026-12-26)

The engine's UI and all of the game's UI code draw through `engine.ui.paint`, a thin API over `libmason_paint`
(`mason/paint.h`, ABI 2). Skija is gone from engine-ui and from the game; it stays in the editor's own widget kit
(Mortar: SVG, paragraphs).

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

Proof: every
`*DocumentGateTest`, the visual fixtures and the game's GL suites.

## 4. The native sources

| File | What |
| --- | --- |
| `ui/include/mason/ui.h` | the C ABI (`mui_*`): four calls a frame, `mui_call`, and what the runtime asks its host |
| `paint/src/ui_abi.cpp` | one `mui_instance`: the session, scripts, texts, assets and painter of a document, and the table of operations by name |
| `ui/src/session.*` | joins the parts of a document and drives them in one order; the parts do not know each other |
| `ui/src/value.*` | the one structured value and its encoding |
| `ui/src/document.*`, `animation_model.*`, `record.*` | immutable documents; reading and writing their records, for files and for the runtime |
| `ui/src/style.*` | properties, selectors, compiled sheets, the cascade |
| `ui/src/instance.hpp`, `tree.cpp`, `layout.cpp`, `geometry.hpp` | elements and their layers, components, tree edits, restyling; Yoga, placement, paint order, hits |
| `ui/src/animation*.*` | clocks, transitions, clips, tweens, state machines |
| `ui/src/input.*`, `events.cpp`, `focus.cpp`, `drag.cpp`, `action_map.cpp`, `text_field.cpp`, `text_edit.*` | the interaction model |
| `ui/src/data.*`, `binding.*` | the document's view of its host: scopes, drafts, calls; bindings and lists |
| `ui/src/host_data.*`, `ui/include/mason/ui_data.h`, `paint/src/ui_data_abi.*` | the host's side: roots, actions, posts, the queue, epochs, what it offers (`mud_*`) |
| `ui/src/script*.*` | Lua: contexts, the `ui` API, graphs, journal, budgets, debugger |
| `ui/src/l10n.*`, `access.*` | messages and plurals; the semantic tree |
| `ui_host/*` | what surrounds a document that runs (section 6); the editor compiles the same sources |
| `paint/src/ui_text_layout.*`, `ui_sprite.*`, `ui_looks.*`, `ui_paint.*` | measuring and breaking text, sprites, the house looks, the painter |

Things that cost time before they were found:

- **One-element braces.** `{Array{...}}` and `Array{array}` are a list of one to GCC and Clang and a copy of the inner
  array to MSVC. Never write them; build such a list with `push_back`.
- What every element is asked at every frame (`Element::visual`, `Instance::focus_scopes`) is read once per change, not
  looked up by name. Both together were most of the cost of an idle frame.
- A document may close itself from a handler: `NativeUi.close` waits until the call it is in returns.
- An element is a number to its host. The number of one that left the tree answers nothing; the same element is always
  the same `UiElement` object for as long as somebody holds it.

## 5. The Java facade

`UiDocuments.open` makes a `UiDocumentView` of a `UiDocument`: a `UiDocumentInstance` (the binding is `NativeUi`) with its
`UiInputRouter`, and what the host paints of it. All of them are handles without rules or state of their own. The game has
no event handlers and no data subscribers in Java, so there are none here either; a test asks for what is missing with
`UiDocumentInstance.call(operation, ...)`. What the runtime asks its host is registered with `UiDocumentInstance.answer`.
A new operation is one entry in the table of `ui_abi.cpp`; a changed function signature or question needs a new `MUI_ABI_VERSION`.

## 6. A game's documents (`native/ui_host`, OpenMason #220)

- `ImportedDocument` (`mui_document`): a screen of the game's content by its path, run through the editor's own export in
  shared mode (`export_document`), or an `.omui`, `.sbui` or JSON. It never changes and belongs to no thread. Pictures its
  screens showed stay decoded for as long as it is there, so opening a screen again does not decode them again.
- `RunningDocument` = that and `AssetsInUse`: components, sheets, scripts, pictures, sprites and fonts through the document's
  table of dependencies, then the component's own, then the others'. `mui_open_document` gives one to an instance, which then
  asks its host only to `read` files; `mui_open` still takes a document as a value and asks for everything (editor, tests).
- `refuse`: the gate a game opens its screens through, in this order: contracts, providers, features and data roots; the
  export's shared assets; the document's table with its fallbacks. `check_all` lists the findings of all of it.
- `mui_replace_document`: hot reload. The new version has to pass the gate; else the open one stays as it is.
- `graph_code`: graphs as Lua, compiled, or for the game's own exports what the export compiled, for as long as compiler,
  source and Lua signatures are the same.
- `widgets`: the engine's table of widgets, and a game's own (`mui_set_widgets`) for format and runtime at once.

## 7. Proof

The port was compared with the Java runtime while both existed, part by part, on recorded and random traces
(`cenda/tests/ui_*_test.cpp` replay what Java did; generators next to the fixtures in `cenda/tests/fixtures/ui/`). They
need the Java runtime to be regenerated: check out commit 79c8ae74. The Java tests of the runtime then ran against the
facade, and so did every `*DocumentGateTest` of the game, at 0 px.

An intended change of behaviour goes into the recordings of `ui_anim` and `ui_paint` with `fixtures/ui/refreeze.py`; read
the list it prints. Two were made right after the port (2026-12-27): a one-shot clip of a state keeps its pose under
reduced motion, and text with an emoji has a width.
A third on 2026-12-30: a curve with overshoot goes past its ends (`AnimatedProperty::mix`), where the old runtime cut it off; opacity,
colours and sizes stay inside what they can be.

Not checked: macOS. The Skia archives are built without RTTI and bring their own `typeinfo` of the standard exceptions;
where those are compared by address (Mach-O), a `catch (const std::exception&)` of ours may not match.
