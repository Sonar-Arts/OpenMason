# Plugins for the C++ editor

A plugin is data first: a manifest, JSON schemas, and only where that is not enough a script. This is the contract of
OpenMason #87, as the C++ editor (`cenda/apps/editor`, #7) reads it. Version **1.8**.

## Where a plugin lies

In the plugins folder (`~/.local/share/OpenMason/plugins`, `%APPDATA%\OpenMason\plugins`, or the folders in
`OPENMASON_PLUGINS_DIR`), as one of

- a folder with a `plugin.json`,
- a `.zip` or `.jar` with a `plugin.json` at its top or at `META-INF/openmason/plugin.json`.

Files the manifest names are looked for beside it, then from the top. A jar may carry a copy of the game's resources, which is read (`packaged` below) while no
checkout is chosen; Stonebreak's drop-in does that. No code of a jar is run: the Java editor's plugin API (`com.openmason.api`) went with it (#10).

## plugin.json

```json
{
  "id": "mygame",
  "name": "My Game",
  "version": "1.2",
  "api": "1.0",
  "requires": ["other-plugin"],
  "logic": "logic.lua",
  "contributes": { }
}
```

`id`, `version` and `api` are required. `api` is the contract the plugin was made for: it loads in an editor with the same
major number and no lower minor number. An unknown field is an error, so that a typing mistake shows.

A plugin registers after those it requires. If anything of it is wrong, all of it is taken back, the reason stands in
Preferences > Plugins and in the log, and the editor starts without it.

### contributes

Each is a list. Ids are unique within a kind, over all plugins.

| Kind | Fields (* = required) |
|---|---|
| `fileTypes` | `id`*, `name`*, `extension`*, `save` (1.7) `{root*, name*, folder}` |
| `modelContainers` | `fileType`*, `manifest` ("manifest.json"), `objectId`, `title`, `model`, `character` (1.8), `variants`, `states` |
| `gameTargets` | `id`*, `name`, `namespace`, `filePrefix`, `folders`, `writable`, `confirmWrites`, `legacyDefault`, `uiContent`, `resources` |
| `projectTemplates` | `id`*, `name`*, `description`, `category`, `target`, `facts`, `models`, `open` |
| `themes` | `file`*: a theme as in `cenda/apps/editor/themes` |
| `commands` | `id`*, `title`*, `category`, `context` ("global" or a workspace's id), `key` ("Ctrl+Shift+H"); needs `logic` |
| `menuEntries` | `command`*, `id`, `menu` ("Tools"), `order`, `separator` |
| `preferencePages` | `id`*, `title`*, `schema`*, `order`, `file` (in the plugin settings folder) |
| `assetSections` | `id`*, `title`*, `fileType`*, `pointer`*, `schema`*, `order`, and since 1.5 `form`, `place` ("tab" or "metadata"), `in` (["editor"], "export") |
| `assetContainers` (1.5) | `fileType`*, `name`*, `fields`*, and what "Asset containers" below says |
| `numericIds` (1.5) | `id`*, `title`*, `fileType`*, `type`*, `folder`*, `number`*, `first` (1), `texturesOnly` (false), `warning`, `reserved` `[{number*, object*, name}]` |
| `objectGroups` (1.5) | `id`*, `title`*, `prefix`*, `pointer`*, `label` |
| `assetForms` (1.5) | `id`*, `files`* |
| `textureActions` (1.2) | `command`*, `id`, `order`, `separator`, `needsTexture` (true) |
| `fxContainers` (1.3) | `id`*, `title`*, `extension`*, `manifest`*, `name`, `target`, `folder`, `selfContained` (false) |
| `textureContainers` (1.4) | `id`*, `extension`*, `texture` ("texture.omt"), `manifest` ("manifest.json"), `checksum`, `written` |
| `uiHosts` (1.4) | `id`*, `target`*, `host`*, `fixture`*, `font`, `widgets`, `looks` |
| `agentTools` (1.7) | `id`*, `summary`*, `file`*; see "Tools for agents" |
| `guides`, `knowledge` (1.7) | `id`* (lowercase), `file`*: Markdown |
| `heldItems` (1.1) | `id`*, `title`*, `folder`*, `grip`, `frame` (`fit` since 1.6), `defaults` `{file*, grips*}` (`is` since 1.6) |

**File types** are listed in the project browser. The ids and extensions of Open Mason's own are taken: `omp`, `omo`, `omt`,
`omsc`, `omui`, `omanim`, `omanimgraph`, `omchar`, `omfx`. A type with a model container opens in the viewer. `save` (1.7) says where a file goes that an agent writes
without naming a folder: `root` is "project", "target" (the game's resources) or "exports", `folder` lies in it (in the target it is a key of its `folders`, or a folder when
there is a `/` in it), and `name` is that of a file without one. Agents write no files of a type that does not say it.

**Texture actions** are the entries of the "Tools" menu in the Texture Editor, which is there only when a plugin has some: exporting what is
open there, say. One that needs a texture can be chosen while a texture with a file is in front; its command asks `texture.current` for it.

**Model containers** say how to find the models in a ZIP with a JSON manifest. A string that begins with `/` is a JSON
pointer into that manifest, any other is the name of an entry. `variants` and `states` are
`{list, name, model, clip}`: `list` points to an array, the others into one of its elements. `model` and `clip` may be
lists; the first that names an entry that exists is taken. A state without a model of its own shows the file's.
`character` (1.8), written like `model`, is the entry of an `.omchar`: tracks of a clip that address a role (`role:<name>`) move the joint it
maps to that role. The viewer says which tracks it leaves out because there is no character or the role is not mapped.

**Game targets**: `folders` maps a file type, or `type.subtype`, to a folder in the game's resources. `resources` says where
those are; the first that is found counts:

1. `environment`: a variable that names the folder
2. `setting` `{page, key}`: a preference page's field
3. `search`: folders looked for from the working folder upwards
4. `packaged`: true when the plugin itself carries a copy (read only)

`within` lists where the tree may lie inside a folder somebody picked, `marker` a folder every such tree has.

**Held items** are what a character can have in its hands in a preview: the model containers in `folder`, a key of the active
target's `folders` ("sbo.item"). A grip is `{socket, position, rotation, scale}`: the socket of the character, and where on it lies
the frame the game holds things in (degrees, about X, then Y, then Z; `scale` is one number or three). `grip` points to it in an
item's manifest; the first that is there counts. An item without one gets its grip from `defaults`: `file` is a JSON file in the
resources, and of `grips`, `{when, grip}`, the first counts whose `when` (pointers into the item's manifest, one of which must be
there; none = always) fits. Since 1.6 a grip may also have `is`, `{pointer: text}`, all of which the manifest must say: for one item by its id. `frame`
`{position, rotation, scale}` is where an item's model lies in the frame that is held; with `fit` (1.6) the model is first moved to the middle of that
and made one unit long at its longest side, for models of any size. A game with several `heldItems` gets one list with a heading for each `title`.

**FX containers** (1.3) are a game's own files for FX: a ZIP of a JSON manifest and everything an `.omfx` has besides its own
`manifest.json`, so the game reads what the engine's runtime reads. "Export FX" in the Particles workspace lists them by `title`; `name` is what
one such file is called ("My Game FX"), else the title. With `folder`, a key of the target's `folders`, files are also deployed: right into the
resources, while `target` is the active game (without one: any game). The FX found in that folder are known to the assets that use FX.
`selfContained` refuses an FX whose pictures do not all lie in it.

`manifest` has the fields of the container's `manifest.json` in their order: texts, numbers, true or false. A text that begins with `$` is filled in:

| | |
|---|---|
| `$id` | the FX's id |
| `$objectId` | the id the game knows it by: `$id` when that has a namespace, else `<the target's namespace>:<id>`, in lower case and with `_` for anything but a letter or digit |
| `$author` | who made it |
| `$format`, `$formatVersion` | of the rest: "openmason.fx", 2 |
| `$checksum` | SHA-256 in lower-case hex over the other entries, sorted by name: the name, a zero byte, the length in 8 bytes (highest first), the content |

Then come the manifest fields of the `.omfx` that are not the format's, and its `extensions`, word for word. When a container is read, the fields without
a `$` must say what they say here, and the checksum must be right.

The engine reads and writes these files itself (`omformat/omfx_container.hpp`), for the game too: it gives `mfx_document_open` (Java: `FxSystem.read`) the
same description as JSON, `{"extension", "namespace", "manifest"}`. Keep the two alike with a test, as Stonebreak does.

What a game wants to know about an FX besides goes into those extensions: an asset section with `"fileType": "omfx"` and the pointer
`/extensions/<key>` is a tab in the "Export FX" window.

**Texture containers** (1.4) are a game's own files for textures: a ZIP with a JSON manifest and an `.omt`, the entry `texture`. UI documents use them like an
`.omt`. "Edit texture" opens the `.omt` as a file beside the container; when that is saved, it is put into the container, whose manifest stays as it is but for two
fields named by JSON pointers: `checksum` (SHA-256 of the `.omt` in lower-case hex) and `written` (the time, "2026-12-29T18:38:15.123456Z").

**UI hosts** (1.4) stand for a game wherever the editor shows, checks or deploys its UI documents, which are below the target's `uiContent`. `fixture` and `font` are
files in the game's resources, the others lie beside the manifest. A target has at most one.

| Field | |
|---|---|
| `host` | JSON, what the game's host offers: `uiApi`, `layoutSemantics` `[id]`, `hostApis` and `providers` `{id: version}`, `roots` `{name: {contract, type, commit}}`, `actions` `{id: {contract, since, params, result, reentrancy, cancellable}}`; what Java's `UiHost.describe()` gives. Documents are checked against it before they are deployed |
| `fixture` | JSON, data for a preview of a document that declares a contract of the game and has no fixture of its own (ui-data-binding.md) |
| `font` | what text is drawn with that names no font |
| `widgets` | JSON, the widgets the game adds: `widgets` `[{type, version, description, role, acceptsChildren, measured, drawsProvider, properties: [{name, type, default, description, keywords}]}]`, with the properties not every widget has, in the order of the inspector, and `aliases` `{old name: type}`. `drawsProvider`: the property `provider` names a draw provider |
| `looks` | Lua, paints what the game paints itself; see "Painting a game's looks" |

Widgets, surfaces and symbols are there whatever game a project is for; draw providers, fixture, font and `host` only while `target` is the active one.

**Schemas** are given in place or as a file name. Understood of JSON Schema 2020-12: `type` (one, or one with `"null"`),
`title`, `description`, `default`, `enum`, `minimum`, `maximum`, `properties`, `required`, `items`, and `format`:
`folder`, `file`, `multiline`, `color`. Anything else is an error rather than a check that is silently not made; `$...` and
`x-...` are ignored. The editor draws the page or section from the schema.

## Asset containers (1.5)

A game's own files for objects: a ZIP of a JSON manifest and the models, textures, clips and sounds it names. Described here, "Tools" gets an editor for them ("SBO Editor...")
and an export of what is open ("Export SBO..."), and files of that type open in the editor. `modelContainers` stays what the viewer and the pickers read models by.

```json
{
  "fileType": "sbo", "name": "SBO", "noun": "Object",
  "model": "model.omo", "texture": "texture.omt", "mesh": "mesh.omo", "sounds": "sounds/",
  "fields": { "version": "1.13", "objectId": "$id", "objectName": "$name", "objectType": "$type", "checksum": "$checksum", "checksumAlgorithm": "SHA-256",
              "omoFile": "$model", "textureFile": "$texture", "meshFile": "$mesh?", "rendering": { "keep": { "layer": "OPAQUE" } },
              "states": "$states", "defaultState": "$defaultState", "sounds": "$sounds", "fx": "$fx?" },
  "states": { "folder": "states/", "model": "model.omo", "texture": "texture.omt", "clip": "clip.omanim", "chooseLoop": true,
              "fields": { "name": "$name", "file": "$file", "model": "$isModel", "checksum": "$checksum", "animation": "$clip" } },
  "types": { "block": "Block", "item": "Item" }, "needModel": ["block"], "textureType": "item",
  "tabs": { "states": 200, "sounds": 500, "fx": 550 },
  "menu": { "export": 200, "editor": 300 }
}
```

`model`, `texture`: the entry for what a file is about; with both, a file has one of them. `mesh`: of a texture, the entry for the model that is made of its picture with every save.
`character`: the entry for an `.omchar`. `sounds`: the folder of embedded sounds.

`fields` are the manifest's in their order. A text that begins with `$` is filled in, with `?` at its end left out when there is nothing (else it is null). `{"keep": x}` stays what it is, `x` at
first: for what sections edit. Everything else always says the same. Fields that are not named here stay, behind these; `extensions` comes last.

| | |
|---|---|
| `$id`, `$name`, `$type`, `$pack`, `$author`, `$description`, `$created` | texts; no description is null |
| `$checksum` | SHA-256 of the main entry, in lower-case hex |
| `$model`, `$texture`, `$mesh`, `$meshChecksum` | the names of the entries the file has, and the checksum of that last one |
| `$states`, `$variants` | lists, described by `states` and `variants`; where there is a `$defaultState` an empty one is null |
| `$defaultState` | its name |
| `$sounds` | `[{event, file, checksum, resource, volume, pitchMin, pitchMax, variation}]` or null |
| `$fx` | `[{event, fx, offset, params, tintFromTexture}]` |
| `$character` | `{file, checksum}` |

`states` and `variants` are `{folder*, fields*, model, texture, mesh, clip, chooseLoop}`: each lies in a folder of its name below `folder`, its entries have the names given here. Its `fields` know `$name`,
`$file` (the entry with what it is about), `$isModel`, `$checksum`, `$mesh`, `$meshChecksum`, `$model` (`{file, checksum}`: a model instead of the file's, or null) and `$clip`
(`{file, checksum, clipName, duration, fps, loop, requiredParts}` or null). With `$file` every state has content of its own, and the default one's is the file's main entry; with `$model` states only replace
the model when they want to. `chooseLoop`: whether a clip repeats is decided here, else the clip says it.

| Field | |
|---|---|
| `gather` | `{into*, fields*}`: fields that older files have at the top of the manifest. They are read as if they were in the object `into` (a JSON pointer) and are moved there, in this order, when an edited file is saved |
| `types`, `needModel`, `textureType` | what `$type` can be, each with what it is called; which of them a texture alone cannot, and the first choice when a texture is exported |
| `folderBy` | a pointer to the part of the target's folder key: "sbo" + "." + what stands there |
| `openIn` | the part of that key for where the file dialogs begin |
| `fileName` | of a new file without a name ("object") |
| `example` | `{id, name}`: shown in empty fields |
| `idList` | "entities": a button beside the id lists the ids the game has, under this name |
| `tabs` | `{states, variants, sounds, fx, character}`: the order of the editor's own tabs among the sections. One that is not named is not there; "Metadata" has 0 |
| `menu`, `textureMenu` | `{export, editor}`: the order in "Tools" and in the Texture Editor's; not named = no entry |

The engine reads and writes these files itself (`omformat/container.hpp`), and a running game reads them the same way: `mct_open` (`mason/container.h`; Java: `AssetFormat.of(json)`, then
`read`) takes a description as JSON, with the fields `name`, `manifest`, `model`, `texture`, `mesh`, `character`, `sounds`, `fields`, `states`, `variants`, `gather`, `types` and `needModel`; the others are the
editor's and may be there. Keep the two alike with a test, as Stonebreak does. A game may ask that everything a manifest names is there and has the checksum it says; the editor opens a file all the same.

**Sections** are tabs beside the editor's own, or with `"place": "metadata"` parts of "Metadata". What is edited is written to the last of the pointers. `in` says in which windows a section is: "editor", "export".

**Numeric ids** are numbers unique among the objects of one `type`. `folder` is a key of the target's folders; files right in it count, with `texturesOnly` only those of that type without a model. `reserved` numbers
belong to something without a file. Whoever saves a number that is taken is asked first; `warning` says there what comes of it.

**Object groups** are sets of objects: `pointer` leads to the list of names an object is in. Where a game asks for an object, a set can stand too, as `prefix` + name ("#mygame:planks").

## Asset forms (1.5)

A section that a schema cannot draw as the game wants it names a `form` of a script in `assetForms`; `files` run one after the other in one state, 64 MB large, which all plugins share: names of
forms are unique, and so should those of globals be. The section's schema still says what the data is.

```lua
mason.form("drops", {
  load = function(all, asset) return { on = all.drops ~= nil, lines = all.drops and all.drops.default or {} } end,
  draw = function(ui, form, asset)
    local on = ui.checkbox("Custom drop table", form.on)
    if on ~= nil then form.on = on; ui.edit() end
  end,
  check = function(form, asset) end,
  write = function(form, all, asset) all.drops = form.on and { default = form.lines } or nil end,
})
```

`all` is the object that holds the section's field (for "/rendering" the whole manifest); `load` makes a form of it, plain values and no functions. `draw` runs in every frame, changes the form and says so with `ui.edit(label)`: that is one
step to undo, called "Edit <title>" without a label, and everything while one widget is held is one step. `check` says why the asset cannot be saved, or nothing. `write` changes `all`; when that is empty then, it is taken away. Functions that
are missing do nothing. When `load` or `write` fails, it is logged and the section's data stays as it was.

A Lua table has no order and no null, and an empty one is an object. So

| | |
|---|---|
| `mason.list(t)` | says that `t` is a list, also when it is empty (`mason.list {}`). Lists that came from the editor are marked already |
| `mason.object(names, t)` | says in what order the fields of `t` are written: these first, the others behind them by name. What `load` and `write` get in `all` has its order, new fields go behind. Without a mark, and in what comes from the form, `write` goes by the order of the section's schema |
| `mason.names(t)` | the names of its fields in that order |

What `write` leaves alone stays as it was, nulls too. Numbers are written as the schema says: 1 is 1.0 where that wants a "number".

`asset` is `{id, type, model, states, opened, exporting}`: `model` is false for a texture, `states` the names of its states now, `opened` another number for every file that is opened.

`mason.objects`:

| | |
|---|---|
| `list()` | `[{id, name, type, file}]` of the active game; `file` is the file type |
| `values(pointers)` | `[{id, name, type, file, value}]`, those that have something at the first pointer that is there |
| `groups()`, `members(name)`, `describe(ref)` | names of all sets, without their prefix; the ids in one; a text about an id or a set |
| `number(type)` | `{title, next, taken}` or nil, with `taken` `[{number, object, name}]`; `holder(type, number, id)`: `{object, name}` of another object that has it, or nil |
| `recent()`, `used(ref)` | what was picked last, by whatever picks; `used` puts one in front |
| `json(path)` | a JSON file of the game's resources, or nil |
| `revision()`, `refresh()` | another number when a file of the game changed: for what is worth being remembered. Files are looked at every two seconds; `refresh` does it at once |

`ui` is Dear ImGui with fewer words. Lengths are at the standard font size. An input returns the new value when it changed, else nil.

| | |
|---|---|
| `text(s)`, `dim(s)`, `wrapped(s)`, `colored(s, 0xAARRGGBB)`, `tone("error" "warning" "success", s)`, `error(s)`, `heading(s)` | `error` is a line in the colour for that, set in; `heading` the capitals over a line |
| `separator()`, `gap(h)`, `same_line(x)`, `indent(w)`, `unindent(w)`, `spacing()` | `x` from the left edge of the window, or nothing |
| `width(w)` | of the next input |
| `button(label, w, h)`, `small_button(label)`, `soft_danger(label, w)` | true when pressed |
| `checkbox(label, on)` | |
| `input(label, text, hint, enter)` | with `enter` a second result: true when that was pressed |
| `int(label, n)`, `number(label, n, step, fast, format)`, `number3(label, {x, y, z}, format)` | `int` has steps of 1 and 100, `number` buttons only with a `step`; a format as "%.2f" |
| `slide_int(label, n, from, to)`, `slide(label, n, from, to, format)` | |
| `combo(label, shown, function() .. end)`, `selectable(label, on)` | |
| `popup(id, function() .. end)`, `open_popup(id)`, `menu_item(label, shortcut, enabled)` | |
| `table(id, {columns = {..}, flags = {..}}, function() .. end)`, `row()`, `cell()` | begins with a row of the columns' names. `flags`: "borders", "inner_h", "row_bg", "fit", "stretch", "scroll_x" |
| `group(function() .. end)`, `scope(id, function() .. end)` | `scope` keeps equal labels apart |
| `rounding(r, function() .. end)` | of frames |
| `hovered()`, `right_clicked()`, `help(s)` | of the last item; `help` is a tooltip |
| `shift()`, `ctrl()`, `pressed(key)` | "C", "V", "Delete", "Backspace" |
| `available()` | the width that is left |
| `edit(label)` | the form changed |
| `tile(id, ref, size, label)` | a button with the picture of an object or, without one, with the label; `picture(ref, size)`: true when there was one |
| `pick(key, title)`, `picked(key)` | opens the list of objects ("Pick Object" without a title), those of all file types with `numericIds`; in a later frame, once, what was chosen, "" for nothing |
| `taken_ids(type)` | opens the list of numbers |
| `strip(id, w, h, parts)` | something painted, below |

A strip is painted by the script. `parts` is a list of `{id, x, y, w, h, paint, selected}`, later ones lie on top. `paint(g, x, y, w, h, s)` gets its place and `s` `{hover, press, selected}`, each easing between 0 and 1. `strip` returns
`{hovered, clicked, right}`, the ids of the parts under the mouse; a click counts when the button goes down. While something is painted there is only `g`, no `ui`.

`g` has `fill(x, y, w, h, color)`, `round(x, y, w, h, r, color)`, `outline(x, y, w, h, r, width, color)`, `text(s, x, cy, align, weight, size, color)`, `fit(s, x, cy, width, weight, size, color)` (cut with "..."), `measure(s, weight, size)`,
`badge(x, cy, s)` (returns its width), `badge_width(s)`, `picture(ref, x, y, w, h)` (true when there is one). `align` is "left", "center" or "right", `cy` the middle of the line, `weight` "regular", "medium" or "bold". Sizes: `g.control` 13, `g.label` 12, `g.caption` 11.
Colours are 0xAARRGGBB; `g.theme` has `surface`, `hover`, `accent`, `accent_hover`, `on_accent`, `text`, `dim`, `faint`, `border`, `strong`, `separator`, `badge`, `error`, `danger`, and `g.mix(a, b, t)`, `g.shade(c, by)`, `g.alpha(c, a)` make others.

Where a script fails, its section says that it cannot be drawn, and the log says why. A call that takes longer than a second is stopped; after the third time in a row that section is not drawn again until a file is opened. An asset whose `write` fails cannot be saved once somebody changed something in that section.

## Tools for agents (1.7)

The editor is an MCP server; `agentTools` adds groups of tools to its own. `id` ("mygame.assets") and `summary` are what the catalogue of groups shows, `file` has the tools:

```json
{ "tools": [
  { "name": "crate_list", "description": "List the game's crates.", "does": { "asset": "list", "fileType": "crate" },
    "inputSchema": { "type": "object", "properties": { "query": { "type": "string", "description": "Part of an id or name" } } } },
  { "name": "crate_count", "description": "How many crates there are.", "does": "script", "inputSchema": { "type": "object", "properties": {} } }
] }
```

Names are unique over the editor and all plugins. `inputSchema` is JSON Schema without the limits above: it is what clients get. `"does": "script"` is a function of the plugin's logic,

```lua
mason.tool("crate_count", function(arguments) return #mason.target.list({ folder = "crates" }) .. " crates" end)
```

which returns a text or a value (sent as JSON); `error("why", 0)` refuses. Anything else is one of the editor's operations on asset containers, `{asset, fileType, type}`. Those of the first
kind may name several file types; of two objects with one id that of the first type counts.

| `asset` | Arguments | |
|---|---|---|
| `list` | `query`, `kind` (a file type), `type`, `limit`, `offset`, `refresh` | the game's objects, best match first |
| `manifest` | `asset` | what the file says |
| `mesh_summary` | `asset`, `state`, `variant` | parts, counts, bounds, materials, sockets |
| `face_data` | and `part`, `face_ids`, `offset`, `limit` | the corners, normal, material and UVs of each face |
| `check_winding` | `asset`, `state`, `variant`, `part` | faces that point inwards and other trouble |
| `texture_describe` | `asset`, `state`, `variant`, `material`, `rect`, `tolerance`, `max_colors`, `alpha_threshold`, `rle`, `hex`, `rulers` | a picture as text |
| `texture_export` | `asset`, `state`, `variant`, `material`, `out`, `inline`, `max_size` | as a PNG in the exports of the user, or in the answer |
| `open` | `asset`, `state`, `variant` | a copy of the model, in the Model workspace |

These are about one file type:

| `asset` | Arguments | |
|---|---|---|
| `export` | `params`, `file_path`, `prompt`, `overwrite` | a new file of the model that is open, or with `params.source` "texture" (or `params.omt`) of a texture |
| `draft_open` | `asset`, `timeout_seconds` | opens a file in the editor's window for it |
| `draft_get` | | the manifest of what is open there |
| `draft_set` | `patch` | changes fields of it, one step to undo |
| `draft_save` | `file_path`, `prompt`, `overwrite` | |
| `item_mesh` | `items`, `dry_run`, `merge`, `depth`, `alpha_threshold`, `timeout_seconds` | makes the meshes of objects that are only a texture, of all or those of `type` |

`export` and `draft_save` need the file type's `save`. `params` and `patch` have the fields of the container by the names they have in its manifest: texts as they are, `sounds` as
`[{event, file or resource, volume, pitchMin, pitchMax, variation}]` (in a patch `filename` names a sound that is embedded already), `states` `[{name, omo or omt or model, clip, loop}]` and `variants` `[{name, model}]` only in
`params`, the character as the path of an `.omchar`. A section without a form is set by the name of its field and checked against its schema. What else a game wants to say, or to say in other words,
a script among the `assetForms` tells:

```lua
mason.agent("crate", {
  describe = function(now, read, asset) return { id = now.id, lines = now.drops } end,  -- draft_get, draft_set
  manifest = function(read, now, asset) return read, { gameplay = now.drops } end,      -- manifest; the second goes beside it
  patch = function(patch, forms, asset) forms["mygame.drops"].lines = patch.lines end,  -- changes the forms, by the ids of their sections
  export = function(params, asset) return { drops = params.lines } end,                 -- the manifest a new file begins with
})
```

`read` is the manifest as it is in the file, `now` as a save would write it. Each function is optional. With `patch` the editor still takes the container's own fields from the patch, which the function may change before. In these four
null is there: it is `mason.null`. `error("why", 0)` refuses, and the text is the answer.

`guides` are topics of `describe_api`, `knowledge` packs of the tool `knowledge`: Markdown with a heading and sections (`## `). Their files are looked for beside the manifest, then in the whole plugin.

## Logic

One script, in Lua for now; C# is to follow, so the contract has nothing of a language in it. Host functions take one object
and return one value; events carry one object. Values are null, booleans, integers, numbers, strings, lists and objects.

```lua
mason.on("projectOpened", function(project) ... end)
mason.command("mygame.check", function() ... end)
local target = mason.target.active()
```

`mason.command` handles a command the manifest declares, `mason.tool` (1.7) a tool whose `does` is "script"; one that nothing handles fails the plugin.

| Function | Arguments | Result |
|---|---|---|
| `editor.info` | | `{api, plugin, version}` |
| `editor.status` | `text` | shows it in the status bar |
| `editor.open` | `path` | true when it opened |
| `log.write` | `text`, `level` ("info", "warning", "error") | |
| `project.current` | | `{name, path, target}` or null |
| `texture.current` (1.2) | | `{path, name, width, height}` of what is in front in the Texture Editor, or null; `path` is "" until it is saved |
| `target.active` | | `{id, name, namespace, resources, writable}` or null |
| `target.folder` | `type`, `subtype` | the folder, "" for none |
| `target.list` | `folder` | every file below it |
| `target.manifest` | `path`, `entry` ("manifest.json") | the JSON manifest inside a container of the game |
| `plugin.read` | `path` | a file of the plugin as text, or null |
| `settings.get` | `page` | the page's values |

| Event | Payload |
|---|---|
| `started`, `stopping` | |
| `projectOpened` | `{name, path, target}` |
| `projectClosed` | `{path}` |
| `targetChanged` | `{id}` |
| `fileOpened` | `{path, type}` |

A script has 64 MB and no files, processes or modules. A call that takes longer than two seconds is stopped. An error in a
command or an event is logged; an error while the script loads fails the plugin.

## Painting a game's looks

The `looks` of a UI host are a script of their own, apart from the plugin's logic: a C++ editor cannot call the painters of a game, so this paints the same. It names its
painters when it is loaded:

```lua
mason.surface("mygame:slot", function(c, x, y, w, h, scale) ... end, "slot")
mason.symbol("mygame:heart", function(c, x, y, w, h, color) ... end, "heart")
mason.widget("mygame:ItemSlot", function(c, x, y, w, h, scale, e) ... end)
mason.provider("mygame:backdrop", function(c, x, y, w, h, scale, e) ... end)
```

The box is in device pixels, `scale` says how many are a logical one. The last argument is a short name old documents use. A symbol is also asked for its shadow, one pixel
down-right. What nobody paints is the placeholder of the editor, and so is a draw provider that fails.

`e` is the element: `e.prop(name)`, `e.custom("--name")` (a custom style property), `e.state("hover")`, `e.class("skinned")`; in a widget `e.provider()` paints the draw
provider it names. `mason.time()` is seconds since the editor started, `mason.millis()` milliseconds since 1970: what moves follows them.

`c` is the canvas:

| Call | |
|---|---|
| `rect(x, y, w, h, paint)`, `round(x, y, w, h, radius, paint)` | a radius is a number, or `{top left, top right, bottom right, bottom left}` |
| `circle(x, y, radius, paint)`, `line(x0, y0, x1, y1, paint)` | |
| `arc(x, y, w, h, start, sweep, paint)` | of the ellipse in the box, in degrees clockwise from the right |
| `path(points, paint)` | `{"M", x, y, "L", x, y, .., "Z"}`; numbers that follow go on with lines |
| `stone(x, y, w, h, radius, colors)` | the engine's stone: `{fill, border, highlight, shadow, drop, dark, light}`; what is not named is left out |
| `image(file, x, y, w, h, options)` | `file` is in the game's resources: PNG, JPEG, GIF, WebP, `.omt` or a texture container. `options`: `smooth`, `alpha`, `tint`, `part` `{x, y, w, h}`, `frame` (from 0) and `kept` (over all frames before it, also where the file takes them away) |
| `image_size(file)`, `frames(file)` | `{w, h}` or nil; the milliseconds of each frame |
| `text(text, x, baseline, size, paint, align)`, `text_width(text, size)` | in the font of the UI host; "left", "center", "right" |
| `save()`, `restore()`, `translate(x, y)`, `scale(x, y)`, `rotate(degrees)` | whatever is left over is put back |
| `clip(x, y, w, h, smooth)`, `clip_round(x, y, w, h, radius, smooth)`, `clip_path(points, smooth)` | |

A colour is `0xAARRGGBB`. A paint is a colour, or `{color, alpha, stroke, cap, join, aa, image, smooth, radial, tint}`: `stroke` is the width of a line, `cap` "butt", "round" or
"square", `join` "miter", "round" or "bevel", `aa = false` leaves edges hard, `image` fills with a picture repeated from the origin, `radial` `{x, y, r, colors, stops}` with a gradient,
`tint` multiplies. A list with a hole in it cannot be handed over.

The script has 32 MB. A call that takes longer than half a second is stopped, and what took so long is not painted again.

## Changing the contract

A new field, kind, function or event raises the minor number (`kPluginApi` in `src/plugin/manifest.hpp`). Anything a plugin
could notice otherwise raises the major number.
