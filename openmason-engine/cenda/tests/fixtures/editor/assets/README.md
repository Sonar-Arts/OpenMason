# What the Java asset editors did (OpenMason #211)

Recorded on 2026-12-29 from the Java editors of Stonebreak's plugin (SBOEditorWindow, SBEEditorWindow, SBOExportWindow, SBEExportWindow, SBTExportWindow with all their
sections; Stonebreak `9c8358126`). The C++ editor is held to it. **Never write any of this from C++.** `AssetStepsFixtureTest.java.txt` is the JUnit test that wrote it (package
`com.stonebreak.openmason.editor`, class path instead of modules), its scripts are the lines below without `after`, `data`, `loaded`.

The game was `test-fixtures/stonebreak/resources`: files, taken numbers and dictionaries come from there. Files there are named as in it ("sbo/blocks/SB_Clay.sbo"), `files/...` are eleven
newer ones that lie here (format 1.9 to 1.13: meshes, held points, FX, neighbour shapes, a fuel table, a character). SHA-256 is lower-case hex. Nothing in a re-save depends on the clock.

| | |
|---|---|
| `resaved.json` | `{description, files: {name: [[entry, sha256, size], ...]}}`: each file opened, given that description, saved. `manifest.json` is the first entry |
| `manifests/resaved-*.json` | the manifest of some of them, byte for byte |
| `steps/*.jsonl` | `{"file"}`, then `loaded` lines (what each section's form holds after opening), then edits one after the other on the open file |
| `manifests/steps-*.json` | the manifest after the last step that could be saved |
| `checks.jsonl` | `{what, file, steps, after, rowErrors, warnings}`: one for every reason not to save. `rowErrors` `{states, variants, sounds, fx}` `{row: text}` are the lines below the rows, `warnings` those of the FX tab |
| `exports.jsonl` | the export windows, below |
| `file_names.json` | the name a save dialog of an export begins with, for a name |
| `fx_presets.json` | the FX the checks were made against: the engine's presets alone (no project, no shipped FX) |

`after`: `{manifest, entries: [[name, sha256], ...]}` of what a save writes at that moment (as if nothing had been saved before), or `{problem, tab}` when the window refuses. `conflict`: the number is taken, the window asks first;
the digests are those of "save anyway". `problemOnlyForAgents`: Java's window saves it, its tools for agents (validateForWrite) do not. `throws`: an exception nobody catches.

Edits: `set` {field: id name type pack author description, value} · `rendering` {layer, transparent} · `state.add` {name}, `.name` {row, name}, `.remove` {row}, `.default` {row}, `.content` {row, content}, `.clip` {row, content},
`.loop` {row, loop: clip loop once} · `variant.add .name .remove .content` · `sound.add` {event}, `.set` {row, event embedded resource content volume variation pitchMin pitchMax}, `.remove` · `fx.add` {event, fx}, `.set` {row, event fx offset
tint params: [{name, values}]}, `.remove` · `character` {content} · `model` {content}, the SBE's base model · `form` {section, form}: the whole form of a section. A content is `{from, entry, label}`: that entry of a file, called `label`
(else as the entry), or `{bytes, label}`, that text; null takes it away. Everything a number field holds is a Java float or int.

Forms, with the names of the Java fields: `game-properties` {hasGameProperties, numericId, hardness, solid, breakable, atlasX, atlasY, flower, stackable, maxStackSize, category, placeable, facing, material, requiredTier, isFuel, fuelBurnTicks,
dictionaries, connectTags} · `neighbour-shapes` [{state, sides: {north: {choice, tag}}, boxes: [[min x y z, max x y z]]}], choice 1 full cube, 2 not, 3 same block, 4 not, 5 tag, 6 not tag · `recipes` [{ingredients: [{item, count}], outputCount,
alwaysSucceeds}] · `smelting` [{inputObjectId, outputCount}] · `fuel-table` [{ingredient, burnTicks}] · `drops` {enabled, defaults: [{objectId, min, max, chancePct}], overrides: [{toolObjectId, drops}]} · `tool` · `weapon` · `held` {enabled, socket,
position, rotation, scale, points: [{name, position, rotation}]} · `entity-type` {index, id}. `data` is what was written for it below `/extensions/stonebreak:gameplay` (null: nothing there).

Exports: `kind`, `source` (what is open), `texture` (from the Texture Editor), `opened` (the form as it begins), `set` (typed over it; `type` and `entityType` are places in the lists), `statesOn` with `seeded` (names of the rows the tick makes),
`states`, `default`, `variants` (a state without `content` keeps what its row had), then `numericId`, `folder`, and either `problem` + `tab`, `conflict`, or `fileName` + `entries`; `status` is the status line. In exports the value of `createdAt` was
replaced by "2026-01-01T00:00:00Z" before the digest; `manifests/export-<what>.json` has all of them in full. A block's atlas tile (7, 2) is the first that no block of the game has: the game's `atlas_metadata.json` is empty.

## Where the C++ editor differs on purpose

- **Meshes.** Java writes back the meshes a file has, wrong or not, and never makes one. C++ makes them with every save: leave the `mesh` fields and entries of texture files out of a comparison, or compare after `resaved` files that have them
  (`files/sbo/items`). In Java a state that is renamed loses its mesh and a new picture keeps the old one.
- **Neighbour shapes** know the states as they are now. The two checks that say "to be mended" are Java's old answers.
- **No description.** The SBO parser of Java reads `"description": null` as the text "null", shows it and writes it back as that text with the next save (`steps/null-description.jsonl`: a file Java itself had just exported). A fault; SBEs are read right.

In `exports.jsonl` the open model was called what its file is called ("Oak Planks"); in the running editor the form begins with the name the model has inside ("Untitled Block"), whatever its file is called.

`tab` is where Java's code sends the window; pressing Save or Export... does not get there: the window's bar hands back the old tab in the same frame (`selectedTab = chrome.render(..)`). Only after "Override" the jump is seen.

`sprites/` (not recorded): two shipped items with their meshes, SB_Snowball (a layer of opacity 0.88) and SB_Coal_Chunk (three layers), for the sprite mesher.
