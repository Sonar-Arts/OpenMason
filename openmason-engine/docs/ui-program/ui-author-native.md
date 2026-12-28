# UI documents as files, in native code (OpenMason #201)

What an editor or a game does with UI documents before one runs: read, check, upgrade and write `.omui` and `.sbui`
archives, find and manage the assets they use, export, compile behaviour graphs, check scripts, read host contracts.
The runtime is [ui-native.md](ui-native.md). The formats and rules are specified by the documents beside this one; this
file only says how the native side is cut.

## 1. Rules

- One implementation per rule, in `cenda/native/ui_author` (or `native/ui`, where the runtime needs it too). Java keeps
  data records and calls.
- Port behaviour, not Java classes: plain structs and functions, no interface with a single implementation.
- A document is one set of structs for the runtime and for authoring (`document.hpp`, `animation_model.hpp`), with what
  only files have (`archive.hpp`). Fields nobody knows are kept in `unknown`.
- Each record is read by one function and written by one function (`record.hpp`). A reader with `Findings` reports; one
  without takes what a program made as it is, and `validate` looks at it later.
- What cannot be done throws `FormatError` with every reason; a warning is a `Finding`.

## 2. Files

| `native/ui_author/src` | What |
| --- | --- |
| `json`, `entries` | strict and canonical JSON; the ZIP container, entry names, digests |
| `archive` | the document as authored: manifest, dependencies, graphs, and all parts together |
| `vocabulary`, `validate` | ids, references, widgets, features; what a document must satisfy |
| `omui`, `sbui`, `sprites` | archives read, upgraded, written, exported, imported; sprite sheets |
| `assets`, `asset_edits`, `export_plan`, `live_index` | sources and resolution, dependency edits, export planning, who uses what |
| `graph_kinds*`, `graph_plan`, `graph_lua`, `graph_editor`, `lua_signatures` | node kinds, checks, Lua, edits |
| `contracts`, `references`, `script_check` | host contracts and fixtures as data; the static checks |
| `abi`, `*_ops` | `mua_call` (`mason/ui_author.h`) and the operations by name |

## 3. The boundary

`mua_call(name, arguments)` with values in the CL encoding, as `mui_call`. A document crosses whole. Java's `WireCodec`
maps records to objects by component names, so that a new field is a new component and nothing else; `NativeAuthor` is
the binding. Native code answers with every field that has a default written out (`Form::kFull`), because Java does not
know the defaults.
