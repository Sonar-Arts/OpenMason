# Plugins for the C++ editor

A plugin is data first: a manifest, JSON schemas, and only where that is not enough a script. This is the contract of
OpenMason #87, as the C++ editor (`cenda/apps/editor`, #7) reads it. Version **1.4**.

## Where a plugin lies

In the plugins folder (`~/.local/share/OpenMason/plugins`, `%APPDATA%\OpenMason\plugins`, or the folders in
`OPENMASON_PLUGINS_DIR`), as one of

- a folder with a `plugin.json`,
- a `.zip` or `.jar` with a `plugin.json` at its top or at `META-INF/openmason/plugin.json`.

The second place lets one jar serve both editors: the Java editor finds its classes, the C++ editor its manifest.
Stonebreak's drop-in does that. Files the manifest names are looked for beside it.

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
| `fileTypes` | `id`*, `name`*, `extension`* |
| `modelContainers` | `fileType`*, `manifest` ("manifest.json"), `objectId`, `title`, `model`, `variants`, `states` |
| `gameTargets` | `id`*, `name`, `namespace`, `filePrefix`, `folders`, `writable`, `confirmWrites`, `legacyDefault`, `uiContent`, `resources` |
| `projectTemplates` | `id`*, `name`*, `description`, `category`, `target`, `facts`, `models`, `open` |
| `themes` | `file`*: a theme as in `cenda/apps/editor/themes` |
| `commands` | `id`*, `title`*, `category`, `context` ("global" or a workspace's id), `key` ("Ctrl+Shift+H"); needs `logic` |
| `menuEntries` | `command`*, `id`, `menu` ("Tools"), `order`, `separator` |
| `preferencePages` | `id`*, `title`*, `schema`*, `order`, `file` (in the plugin settings folder) |
| `assetSections` | `id`*, `title`*, `fileType`*, `pointer`*, `schema`*, `order` |
| `textureActions` (1.2) | `command`*, `id`, `order`, `separator`, `needsTexture` (true) |
| `fxContainers` (1.3) | `id`*, `title`*, `extension`*, `manifest`*, `name`, `target`, `folder`, `selfContained` (false) |
| `textureContainers` (1.4) | `id`*, `extension`*, `texture` ("texture.omt"), `manifest` ("manifest.json"), `checksum`, `written` |
| `uiHosts` (1.4) | `id`*, `target`*, `host`*, `fixture`*, `font`, `widgets`, `looks` |
| `heldItems` (1.1) | `id`*, `title`*, `folder`*, `grip`, `frame`, `defaults` `{file*, grips*}` |

**File types** are listed in the project browser. The ids and extensions of Open Mason's own are taken: `omp`, `omo`, `omt`,
`omsc`, `omui`, `omanim`, `omanimgraph`, `omchar`, `omfx`. A type with a model container opens in the viewer.

**Texture actions** are the entries of the "Tools" menu in the Texture Editor, which is there only when a plugin has some: exporting what is
open there, say. One that needs a texture can be chosen while a texture with a file is in front; its command asks `texture.current` for it.

**Model containers** say how to find the models in a ZIP with a JSON manifest. A string that begins with `/` is a JSON
pointer into that manifest, any other is the name of an entry. `variants` and `states` are
`{list, name, model, clip}`: `list` points to an array, the others into one of its elements. `model` and `clip` may be
lists; the first that names an entry that exists is taken. A state without a model of its own shows the file's.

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
there; none = always) fits. `frame` `{position, rotation, scale}` is where an item's model lies in the frame that is held.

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

## Logic

One script, in Lua for now; C# is to follow, so the contract has nothing of a language in it. Host functions take one object
and return one value; events carry one object. Values are null, booleans, integers, numbers, strings, lists and objects.

```lua
mason.on("projectOpened", function(project) ... end)
mason.command("mygame.check", function() ... end)
local target = mason.target.active()
```

`mason.command` handles a command the manifest declares; one that nothing handles fails the plugin.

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
