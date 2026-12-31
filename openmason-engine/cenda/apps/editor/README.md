# The Open Mason editor in C++

The shell of OpenMason #7: window, docking, project hub, preferences, plugin host, and the first workspace, a model viewer; and
what every editing workspace needs (#199): documents, undo, saving, picking, gizmos, the project browser. Workspaces
were ported one by one (#8), and the Java editor (`openmason-tool`) lost each that is here: Character (#202), Animation Graph (#203),
Animation (#204), the mesh tools (#205), Rigging (#206), the scene viewer (#207), the Texture Editor (#208), Particles (#209), the UI workspace (#210), the asset containers of games (#211), and the MCP server, scripting and assistant (#9). It is gone since #10; where this file compares with it, its last source is in the parent of the commit that removed `openmason-tool`. Projects, the plugins folder, plugin settings and `~/.openmason/config.properties` are still the ones it used.

```
cmake --preset editor && cmake --build --preset editor --parallel $(./build-jobs.sh)
build/release/apps/editor/openmason [project.omp | model]        # --help lists the rest
```

`apps/editor/run.sh` does all of it, and so does the IntelliJ run configuration **Open Mason**.

GLFW needs the X11 and Wayland development files on Linux (`xorg-dev libwayland-dev libxkbcommon-dev`). Without the preset
only the core is built.

**To install it** (`package.cmake`): `cpack --preset editor` makes a `.tar.gz` and, where `dpkg-shlibdeps` is, a `.deb` on Linux, a `.zip` and an installer on Windows, a `.dmg` on macOS.
The program has its resources in it; beside it lie only the engine's two libraries. CI packages it for every commit (artifacts `editor-*`), and a release has the packages of every platform.

| Folder | What | Knows |
|---|---|---|
| `src/core` | values and JSON, files, settings, commands and keys, themes, projects, documents and histories | nothing else |
| `src/plugin` | manifest, schemas, file types, game targets, their files, script logic, the host ([contract](../../../docs/plugins.md)) | core |
| `src/model` | `.omo` and containers to something drawable, models being edited and the tools for them, characters, animations, animation graphs and how they play, what a game has to hold, a template's models, the engine's own histories | core, plugin, the engine |
| `src/paint` | a texture being painted: pixels, masks, layers, selections, the tools and what they move, noise, palettes, `.omt` documents | core, the engine |
| `src/fx` | an FX system being edited: `.omfx` documents, graphs of modules, the timeline, how it plays, presets, games' containers and what is exported, the FX a project knows | core, plugin, the engine |
| `src/uidoc` | a UI document being edited: its tree, commands and history, files and recovery, the project's assets, how it runs in a preview, what a game's plugin says about its UI, the operations of agents | core, plugin, the engine |
| `src/script` | scripts for agents and for `openmason --script`: the commands, the JSON op batch (the format that stays), Lua's `om` module over them (interim), a run as one step, the library | core, model, paint, uidoc, agent |
| `src/assistant` | the assistant: conversations and their files, the server of a language model, what is sent to it, tools and who may run them, libalex | agent, core |
| `src/view` | camera, viewport (the engine's own passes and shaders), a model being edited and its marks, picking, gizmo, points to drag, a character's joints and sockets, its own eyes, the geometry of a canvas | model, OpenGL |
| `src/app` | window, ImGui, workspaces, save prompts, project browser, hub, viewer, models, import, node canvas, characters, graphs, animations, textures, particles, preferences; `app/uidoc` the panels of the UI workspace | everything |

- **The picture is the engine's.** The viewer draws through `mmd_*` with the shaders in `engine-core`, and models are loaded by
  the engine (`mason/model_load.h`), as for a game.
  Compared with the Java renderer while there was one, pixel for pixel.
- **An `.omp` keeps what this editor does not know**: it is changed in its JSON, never rebuilt.
- **A workspace** derives from `Workspace`, is registered with `Workspaces`, and docks every panel it has in `build_layout`.
  Several in one place: `Workspaces::dock_tabs` keeps their order. Panels or places changed: raise its `layout_version`.
- **Panels as they were in the Java editor** (`app/java_layout`): a workspace that names its Java panels in `java_panels` takes over somebody's arrangement of
  them, once, when it has none yet or its `layout_version` went up; View > Layout > "Load from Java Editor" does it again. It is read from that editor's
  `openmason-tool/imgui.ini`, below the folder this one was started in or one above it, the latest first. "Reset to Default" there gives the editor's own.
- **On Linux it runs on X11** (XWayland), because a Wayland program may not place the windows panels are dragged into;
  `OPENMASON_WINDOW_SYSTEM` overrides. The window itself, its events and what NVIDIA's driver must not do are the platform layer's (`native/platform`, `mason/platform.h`), which the game uses too.
- **A panel dragged out** gets a window without the desktop's title bar, as in Java: one the window manager moves cannot be docked
  again. GLFW's window hints stay set, so one meant for the main window alone is cleared after it was made.
- **Text ImGui draws is ASCII**, but for the dot of the hub, which the font has. Tab bars with menus go inside a `RightClickGuard`.

## Ported screens match the Java editor

**For now the editor keeps the Java editor's UI style** (OpenMason #8), for new things too: no screen gets a look of its own while the ports are going on.

**Parity is expected. An improvement needs explicit permission, or has to be asked for.** A screen or workspace that is ported has the Java editor's controls, texts, measures, defaults and behaviour, also where
those look odd. Before writing one, read its Java view code and take the numbers from there; afterwards compare the two side by side.

- Adding what Java does not have, leaving something out, or fixing what seems wrong there: ask the owner first and wait for a yes, unless they asked for it themselves.
  Telling them afterwards is not asking.
- **What a screen here could already do and Java's could not may stay when it is genuinely useful** (the owner, 2026-12-28), drawn as the panel around it is: the same rows, small buttons, dim
  headings and tooltips, after Java's own controls and never instead of them. It is listed with the differences too.
- A difference that cannot be avoided, or was agreed on, is written down in the section of that screen, with the reason.

Agreed on (2026-12-28), for the whole editor:
- Turning the mouse wheel up moves closer. In the Java editor it moves away, half as fast.
- "Open Model..." lists every file type the editor opens, and "Save Model" is named after what is in front ("Save Character").
- The blank model is called "New Model", has no texture, and is unsaved only once it was edited. Java's is "Untitled Block", gray, and unsaved from the start.
- The menus are Java's (`Editor::draw_file_menu` and its neighbours), entry for entry. Without "Edit Stats Overlay", which measured
  the Java overlays (agreed on in #10). Not in Java: "Viewer" in Tools, and
  "Load from Java Editor" in Layout. **A command goes into no menu by itself**: it has a key and a line in the preferences. Nothing stands in a menu greyed out for another workspace.

## An editing workspace

`Placer` in `tests/editor_ui_test.cpp` is a small one that uses all of this.

- **Documents.** Derive from `Document` (`core/document.hpp`): `type`, `bytes`, and `read` to open one. Keep them in a
  `DocumentSet` that `Workspace::documents` returns; then Undo, Redo, Save, Save As, Save All and every question before something closes
  work. `draw_document_tabs` draws their tabs.
- **Undo.** Push a `StepHistory::Step` after each edit; steps with the same `merge_key` in a row are one. A session of the engine
  that has a history (`cc_charedit`, `cm_author`, `cg_doc`) becomes the document's: `history_ = make_unique<GraphHistory>(doc)`.
- **Saving.** A file is written beside itself and renamed. It is refused when its content is not what was read, and `SaveFlow`
  asks. Never write a document's file any other way.
- **Files.** Register `{file type, workspace}` in `Workspaces::openers()` and implement `open_file`. The browser, dropped files,
  the open dialog and the command line all go through `Editor::open_path`. The viewer has every model container nobody else took; an `.omo` opens in the Model workspace.
- **3D view.** `ViewportPanel::draw` does camera, gizmo (`Hold`) and clicks. `Viewport::shapes()` takes lines and shapes for the next
  picture (`mdd_*`), `pick` answers a click, `hover` the mouse without waiting. A mesh that is edited brings its own `PickTable`.
- **Gizmo.** The Java editor's to the last bit, with two differences: its middle scale box works (there it moves nothing), and turns and
  scales can be snapped. `gizmo_drags.txt` is recorded from Java (`GizmoDragFixtureTest`), never from here.
- **Points to drag.** `ViewportPanel::Points` (`view/point_drag.hpp`): the mouse takes hold of the nearest one and moves it in the plane that
  faces the camera. For an object with a transform take the gizmo. Animations handle the mouse themselves and only use `PointDrag` to take hold.
- **Something in a hand.** `HeldView` (`app/held_view.hpp`): the items of the active game, as its plugin's manifest describes them (`heldItems`), on
  the pose a view shows, also from the eyes. `draw_choice` is the list, `place` the scene to draw; a view needs nothing else. Held to the Java previews by
  `editor_animations` (`fixtures/editor/held_items`: `java.json` and `places.json`, recorded from Java only) and compared in pictures. Not in Java: blocks.
- **Keys.** A command with the workspace's id as its context works in it only. `Workspaces::in_use` is the workspace somebody works in: a window of its own that has
  the focus, else the one in front; keys, Undo and Save go there. A workspace whose panels take keys themselves says so with `panels_first`: commands get what is left.
- **Session.** `save_session` / `restore_session` with the fields of the Java editor (`ProjectFile::scene`, `session`, `model`). Give
  `WorkspaceInfo::session` the Java workspace's name. What a project says of workspaces that are not here yet stays.
- **Thumbnails.** `ProjectBrowser::thumbnails().set_maker(type, ...)` for a file type with a picture of its own. Those of models and textures are the Java
  editor's to the pixel (`model/asset_picture`); a game's containers are drawn. UI documents are painted as they run (`app/uidoc/ui_thumbnails`),
  also the Java editor's picture. A maker that needs something of the window's thread comes from `set_maker_source`.
- **Project browser.** The Java editor's, checked against pictures of it. Different: it lists every type the editor knows, in all folders (there models,
  textures, scenes and UI documents, in fixed ones); the arrow of "Sort" is one (there a broken letter); the view is kept; a file
  without a picture shows its type on a dark tile (there nothing). The viewer, which Java does not have, shows it with a second tab for the game's files.

## The project hub

`Hub` (`app/hub.hpp`) is what shows without a project: the Java editor's home screen. Templates and projects are cards or rows of `app/cards.hpp`, which any
page that offers things can use; they are ordinary ImGui items, sized with `points()`. The panel about what is chosen slides over the page, so that nothing
under it moves. The house at the right end of the menu bar comes back here (`project.close`); the hub itself has no menu bar, as in Java, but the commands keep their keys.
Its measures are the Java hub's, checked against a picture of it.

The editor is drawn at the same size on every display, as the Java one is, unless Preferences > Common > "Follow Display Scaling" is on.

Different from the Java editor, agreed on: a new project does not write over one that is there.

## Preferences and dialogs

`PreferencesWindow` (`app/preferences_window`) is the Java editor's, checked against pictures of it: outside the sidebar's letters they are the same to the pixel. What is
changed counts with OK or Apply (`Values`), keys at once; Cancel, the cross and Escape take back both. `app/preference_rows` has its rows: use them for a new page or setting.
A plugin's page is made from its schema: a folder gets a section of its own, with where the game's resources are when the target reads it; everything else is a row.
Numbers are written as Java does ("3.0"). The projects folder and the size of vertices are really shared: the Java editor keeps the camera, the grid step, the gizmo, theme, density and
keys in files of its own.

Dialogs: `begin_dialog`, then the content, then `DialogButtons` (`app/ui.hpp`), which has the Java editor's sizes, order and keys.

Different from the Java editor:
- "Common" has a section "Display" more: display scaling (agreed on) and VSync.
- Not in the Java editor: "Browse..." beside the projects folder, and a filter over the keybinds, by name or key.
- Keybinds: one section a workspace, and "Global" for what works in all of them, such as Undo, Open and Save. J, F and X can be chosen here, so they are not among the fixed controls. Every key
  can be captured, arrows too. "Reassign" leaves the other command without a key, as its text says; there it went back to its default, and both had the same one.
- "Plugins" says what plugins can add here and how they are found.
- Unsaved work: several documents can be open, so those are listed; "Not Saved" (`SaveFlow`) has no Java counterpart.
- Import does not replace the open model, so there is no warning about it.

## UI documents

The UI workspace (`app/uidoc/ui_workspace`) edits `.omui` screens and components; `.sbui` exports open as a copy. It is always there, the second tab, as in the Java editor.
`uidoc/` knows the documents without a window, `app/uidoc/shared.hpp` is what its panels share. The editor (`Editor::wire_ui_documents`) gives it the project, the game and its place among the others.

- **The game** (`uidoc::GameUis`, one for the editor) is read when it is first needed and forgotten when the target changes; open documents are then shown anew. Without one documents still open.
- **Saving.** A new document goes to the place its id has in the project, without a question, unless a file is there. Save Project writes every document that has a place, and clean ones whose view
  changed; what could not be saved is named in the status line. `UiWorkspace::flush` puts typed Lua and the graph window's edits into the documents before anything is saved, asked about or closed.
- **Close documents with `Documents::close`**, not through their set: their recovery copy goes with them. What is unsaved when the editor ends otherwise is offered at the next start.
- **Keys** are the Java editor's ("ui.*"); Undo, Redo, Save and Open are the ones for everything. They work while a panel has the focus; in a preview only those of View and File do. The arrows move
  what has a place of its own (Shift: ten times as far), one step as long as a key is held.
- **The canvas** (`app/uidoc/canvas_*`) shows the texture a `Stage` paints; at 100 % exactly those of the runtime: there and at its multiples the picture lies on whole
  pixels (`CanvasTransform::sharpen`), and the mouse is reckoned from there too, while the stored view stays. `canvas_design` is the mouse on the elements, one step a
  drag, `canvas_overlays` what is drawn over them; the maths is `uidoc/{canvas_transform,resize,snap,drop_targets,align}`. Look elements up by key in every frame: a reload ends them. In a preview
  the keys come from `KeyTap`, straight from GLFW, from every window of the editor: ImGui's focus decides whose they are. In a window of its own the CPU paints, whatever the list says. The same thirty clicks and drags in both editors saved the same file,
  byte for byte, and 60 pictures of the designer are the Java editor's but for some 20 to 110 pixels nobody can see at edges of letters.
- **Behaviour graphs** (`app/uidoc/graph_*`) are edited in a copy (`uidoc/graph_session`) with one history for all graphs of the document; Save makes one step of it, merged with what
  changed there meanwhile (`replace_graphs`). An edit is `session.edit([&](Graphs& e) { ... })` with the native graph editor; questions go to `session.ask()`.
- **Sprite sheets** (`app/uidoc/sprites_*`) are edited in a `SheetDraft`; Apply writes the file as one step. What a drag does is `uidoc/sheet_drag`, where the pieces of a sprite land
  `native/ui/src/sprite.hpp`, for the runtime and the preview.
- **For pictures**: `openmason project.omp --with screen.omui --select title --screenshot a.png`; `--preview`, `--sprites`, `--timeline`, `--pop-out`.

- **Parity**: `tests/fixtures/editor/uidoc` was recorded from the Java editor (`UiDoc*FixtureTest`): some 5000 edits, batches of `ui_ops`, saves, exports, imports, deploys and questions, with a digest of the
  document after each, and 5000 numbers of the canvas and the timeline. `editor_uidoc_replay*` and `editor_uidoc_op_replay` replay them. Never record them from here. Every screen Stonebreak ships runs as in the
  Java host, pixel for pixel (`editor_uidoc_game`), and everything the game paints itself comes out as the game paints it (`editor_uidoc_looks`; how: [plugins.md](../../../docs/plugins.md), "Painting a game's looks").
- **Pictures**: some 700 of panels, menus and dialogs, taken with the same clicks in both editors. What differs is edges of letters, and what is listed here.

Kept as Java has it, though it looks odd: "Custom" in the list of sizes does nothing; a zoom from the list goes about the middle of that list; what is dropped over a button goes into it; the canvas takes
drops from the palette only; Escape in a popup also lets go of the selection; px to % keeps the number; a colour field takes any word; the error line of the style sheets stays when another sheet is chosen; an
unapplied sprite sheet does not count as unsaved; exports go to "Exports/UI", which "UI Assets" does not list; completion of Lua takes the first entry; the script panel does not count as focused; a document whose
last clip was deleted keeps the view of its timeline. The canvas shows a mark for item icons and models of the game: those need the running game, as in Java.

Mended, with the owner's yes (2026-12-29):
- "New UI Screen", "New UI Component", "Export" and the recovery list open. There the Designer took the focus in the same frame and closed them, so nobody could export or deploy from there.
- What is typed in a field and left with a click on something else (another element, key or sheet, the tab of another document) goes to what it was typed for; there it went to the new
  one, or was lost. Details, the style sheets and the timeline keep showing that until the field is done (`FieldHold` in `shared.hpp`), so a new field needs nothing for it.
- Style sheets: rules that match are marked in the document's own sheets too, and "+" works as soon as something is typed. There only shared sheets were marked, and "+" waited for Enter.
- The cross in a search field clears it, and the empty room below the hierarchy takes drops.
- The canvas follows a clip in every frame; there twice a second. All of a state machine's transition can be reached (it has two lines), and each drag of its blend is a step.
- At 100 % and its multiples the canvas is sharp; there "Fit" and zooming could leave the picture between two pixels, blurred.
- A preview in a window of its own gets the keyboard; there only the main window's keys reached it.
- "Graphs..." on a document without graphs is no edit: the empty graph it begins with gets into the document when something is in it. There the window was unsaved at once, and saving the project added it.
- Save in the graph window saves a document that has no file yet, as the workspace does; there it asked for a path and wrote nothing. One that has a file still only gets the edits.
- Save and Save As put waiting graph edits into the document first; there only what saves everything did. When the document refuses them nothing is written, and the line below the canvas says why.
- In the palette of nodes the arrows and Enter only add the node; there Enter could also press "Add comment here".

Different from the Java editor besides:
- The questions about unsaved work and the file dialogs are the editor's own, and typed Lua counts there, also when a tab is closed. A file that somebody else changed can be written over from there. Ctrl+O is
  "Open File" for everything; "Open UI Document..." asks for those alone.
- Graph edits that their document refuses keep a tab, a project or the editor from closing; there they were lost.
- "Graphs..." on a document whose graphs are open with unsaved edits keeps what they are merged with; there the next Save took back what others had changed meanwhile.
- A graph's function that is undone away while its body is open leads back to the events; there the window threw in every frame. The list of graphs is sorted.
- The graphs have a canvas of their own (`graph_canvas`), not `NodeCanvas`: comments are frames, links cannot be chosen, groups are chosen as one, and the debugger draws over it.
- "Pop Out" in the header works; there it ended the program. Home, Ctrl+] and Ctrl+[ work; there the keys were not known.
- In the project browser UI documents have "Refresh Thumbnail" and "Delete...", as every file here.
- Another renderer shows at once; there the old picture, or none, stayed for up to half a second. Dates are in ASCII and the American form.
- Text fields have no limit of 64 to 256 characters. Broken JSON typed for several elements that differ changes nothing.
- A pattern of a text field is a regular expression of C++, without look-behind and Unicode classes; such a one is reported.
- A game's texture container keeps what is in it besides the texture when it is written anew.
- The developer windows behind `-Dopenmason.uidoc.preview` and `-Dopenmason.masonry.preview` are gone; `--with` and `--preview` show a document.

## Models

`MeshDocument` (`model/mesh_document.hpp`) is an `.omo` as the engine edits it (`mason/model_edit.h`) with its undo history, without a window. The Model
workspace (`app/mesh_workspace`, with `mesh_properties` and the Rigging panel) shows it; every tool is a command with a key to rebind (`model.*`).

- **Edits** are `med_*` calls inside `edit()`: one step, all of it or nothing. A drag is `begin`, `go_on` each frame, then `end` or `cancel`. While a drag or a
  tool is open nothing else may edit (`busy()`, `MeshWorkspace::working()`).
- **Vertices, edges and faces go by numbers that edits change.** `MeshSelection::follow` keeps what is chosen across an edit; keep no number anywhere else,
  or let go of it when `numbering()` is another one.
- **The tools** (`model/mesh_tools.hpp`) know no window: `MeshTool::Input` in, an open drag and lines to show out.
- **The picture**: `EditModel` sends only what `take_changes()` names, so a drag costs what it moves. `MeshOverlay` draws lines, points and faces over it.
  On dense meshes short lines fade, and the dots of faces are left out.
- **The file** (`model/mesh_file.hpp`) is written into a copy of the one that was read: what this version does not know stays in it. Saved unchanged, it keeps its bytes.
- **Import** (`model/model_import.hpp`, `app/import_dialog.hpp`): glTF and OBJ, on a thread. The model is new and unsaved; its clips go to `Animations/`.
- **Different from the Java editor on purpose**: parts, materials and transforms can be undone; a cut of the knife happens whole or not at all; a hidden part
  keeps its geometry in the file; loops, rings and merging have keys; an `.omo` has no texture variants (the section did nothing).
- **Toolbars** (`app/toolbar.hpp`) are the Java editor's, to the texts: files and camera above the panels, gizmo, camera and display above the picture, "Camera", "Rendering"
  and "Transform" as panels over its left edge, and labels in the picture. Only Tab changes what is edited: no buttons for it. The grid lies at height 0, wherever the
  model is. The gizmo shows while a part is chosen (Preferences > Model Editor > "Display Mode").
- **"Model Properties"** (`app/mesh_properties.cpp`) is the Java panel as it was before #205. "Edit Texture" opens the face in the Texture Editor (below); a PNG is refused as the
  model's texture, because the file keeps an OMT; a texture that came with the file is called `texture.omt`, not after a temporary file.
- **"+ Part"** in "Rigging" opens the Java editor's "Add Part" pane (`app/mesh_shapes.cpp`): always one block in size, a block and a half from the last.
- **The camera stays where it was when a model opens**, as in Java, and looks at the origin until it is moved: so a project shows the same in both editors. "Fit" keeps the distance.
- **A blank model is there to begin with** (`create_default`), as in Java: at the start, and in a project that records none. Untouched it is no document: nobody is asked about
  it, a project does not record it, and the first model that opens takes its place.

### Rigging

"Rigging" is the Java editor's pane (#206): one tree of parts, bones and sockets, the list of sockets, the inspector of the chosen bone or socket, "Skin", "Shape Keys" and
"Vertex Groups" (`app/rigging_panel.cpp`, `rigging_skin.cpp`, `rigging_shapes.cpp`). Compared with pictures of the Java pane in 33 of its states, scrolled to the same place: at most 37 pixels differ, mostly 0 to 9.

- **The model owns it.** Bones, sockets, weights, shape keys and vertex groups are in the engine's document (`mason/model_rig.h`, `med_bone_*` ... `med_group_*`), and so in its snapshots:
  one history for all of them and the mesh, where the Java editor had four. `model/mesh_rig.hpp` has every edit without a window, one step each. When a vertex
  gets another number, its rows go with it in the same edit.
- **What only the picture shows** is no part of the model: the sliders of the keys and "Hide" (`ShapePreview`), a test model at a socket (`OpenMesh::tests`), "Show Bones" (`view/rig_shapes`).
- **The brush** (`WeightBrush`, `view/weight_heat`): a stroke is one step, and a dab sends the weights it changed (some bytes; `WeightHeat::sent` counts them, `editor_ui_rigging` checks it).
  Left-drag beside the mesh turns the camera.
- **Checked against Java**: `tests/fixtures/editor/rigging` holds edits recorded from the last Java version (`RigStepsFixtureTest` in the tool). `editor_meshes` replays them and compares
  the sections of the file bit for bit, with undo and redo. Never record them from here.

Kept as Java has it: every click on a part opens or shuts its "Part Transform" pane; "Select" of a vertex group works only in vertex mode; a test model without materials is flat and light
grey; a socket that is edited goes to the end of the list; parts that were merged or duplicated have no weights.

Different from the Java editor:
- One history, which the issue asks for. Undo and Redo in "Skin", "Shape Keys" and "Vertex Groups" act on all of it, and bones and sockets can be undone.
- The numbers in the inspector follow the gizmo. In Java they stayed, and the next one that was changed threw the drag away.
- The weights of a part stay when an edit of an opened file changes its number of vertices. Java lost them the first time.
- In the list of sockets the whole row has the tooltip and the menu. In Java the name did not, and a socket of the root could not be chosen there: two widgets had one ID.
- From the list of parts there was here before, after Java's own entries: Rename (also F2 or a double click), Merge, Show Only This, Show All, work on several parts, and "Pivot" in "Part Transform".
- Nothing sets a pose of a bone: the Java editor kept one, but no control of it was left.

## Scenes

A scene (`.omsc`) is models placed in a space. `SceneDocument` (`model/scene_document.hpp`) is one with its undo history, without a window; `SceneViewer` (`app/scene_viewer`)
has the three panels, which lie in the Model workspace as in the Java editor: "Scene Viewer" beside "Model Editor", "Scene Outliner" and "Scene Inspector" at the right. That workspace
is called "Scene" since then, as there.

- **The format** is `libomformat`'s (`omformat/omsc.hpp`). A model is in it by the path of its file and with its bytes. The file counts when it is there, else the copy ("Import to project"
  writes it out), and what has neither is listed as missing and stays in the file through every save.
- **Edits** are methods of the document, one step each; a drag is `begin`, `move`, `end`. Its history is snapshots of the list.
- **One model, one mesh**: `ModelShelf` has each `ModelAsset` once, by its bytes, for all scenes, and the viewer one `GpuModel` for each. None of them is an editable model.
- **A model that is saved** shows wherever it is placed (`model_saved`).
- **What the mouse is on, where a model lands and how a group follows** is `view/scene_space`, windowless. A click takes the nearest box around a model, as in Java, not its shape.
- **Two views in one workspace**: `MeshWorkspace::center()` says which one somebody works in, and with it whose tabs show, what Undo and Save mean and which commands have the keys
  (`Workspace::document_sets`, `command_context`). The project records which was in front.
- **Saving**: alone, a scene without a file asks where, in the project's `Scenes`. With the project, or with everything before something closes, it goes there under its own name.
- **Parity**: `tests/fixtures/editor/scenes` was recorded from the Java editor: 99 steps with the scene after each and the files saved between them (`SceneStepsFixtureTest`), and 1000 picks,
  200 drops and 240 group drags. `editor_scenes` replays them. Never record them from here. With pictures: a scene of 52 models is the same but for some 50 pixels where two surfaces
  coincide, and the panels, menus and tooltips are the same but for what is listed here.

Kept as Java has it: the camera and the switches are saved but are no change; the first "Save As" writes the name the scene had before; a duplicate of "Well 2" is "Well 2 2"; the
number of models counts each time one was added; "*" at a model that changed since the save stays until the scene is opened again.

Different from the Java editor:
- Several scenes can be open, each with its tabs, camera and history. The tabs above the toolbar are those of the view in front.
- "New Scene" and opening another one do not throw the open one away. Java did, without asking.
- Undoing back to what was saved is no unsaved change.
- Turning the camera with the mouse does not choose or let go of anything. In Java the end of every turn was a click, too.
- The scene's keys also work while the outliner or the inspector is in use, and the keys for "Undo" and "Redo" are the ones for everything.
- Opening a scene or a model brings its view to the front. In Java it could open behind the other one.
- What is missing in the project and in the scene stays in the file. Java dropped it at the next save.
- What goes wrong with a drop, "Edit Model..." or an import is said in the line at the bottom; Java only logged it.
- Two texts have "-" where Java showed a broken character for a dash.
- The gizmo is the one every view here has: its lines are a little stronger than Java's.

## Characters

`CharacterDocument` (`model/character_document.hpp`) is an `.omchar` with its model, profile and undo history, without a window. Opened
with a model instead, it is a new character for that. Animations and graphs load their models through it.

- **Edits** are the engine's `cc_char_*` setters inside `edit()`: one step to undo, and none when one of them is refused.
- **`state()`** is everything a view asks each frame, worked out once an edit. Keep the pointer while drawing: it does not change.
- **A pose of your own**: `Scene::skin` (here the overlay's, the reference pose). `draw_character` adds joints, chains and sockets.
- **The workspace is the Java editor's**, panel for panel, checked side by side: controls, texts, numbers of its colours and sizes, names of the undo steps, and its own
  camera, which does not follow the mouse settings (left turns, middle and right pan). What the engine refuses is shown whole, with the Java setter in front (`Refused::said`).
  The buttons of a role can be pressed on a locked character too, and the engine says no, as there.
- **Different from the Java editor**: several characters can be open, each with its own choice, messages and camera; questions about unsaved changes and failed saves are
  `SaveFlow`'s. Without a control, as Java has none: "Frame Character" (F), and an `.omprofile` beside the file, which a character can name but the list does not offer.
- **The model's path** is written relative to the file while at most two folders up lead there. That is no edit.
- **Parity**: `tests/fixtures/editor/characters` was written by the Java editor (`CharacterStepsFixtureTest`), and the same steps give the
  same bytes here. Never record it from here.

## Animation graphs

`GraphDocument` (`model/graph_document.hpp`) is an `.omanimgraph` without a window, `GraphPreview` plays it on a character.

- **Edits** are the engine's operations (`omformat/omanimgraph_edit.hpp`) in `edit()`: one step to undo, all of them or none. `operation()`
  makes one. `state()` is everything a view asks each frame, as with characters.
- **Saved unchanged, the file keeps its bytes**, also one that was not written by an editor. A graph with errors can be saved too.
- **The preview follows the document**: `follow()` once a frame. An edit that changes how it plays builds it again, with the same values
  and in the same states; moving a node does not. What the character and the clips are is in the graph (`editor.preview`): paths
  beside the file, in the project, or whole. `file_of()` finds the file of one.
- **A file chosen in a dialog** is written by `reference_to()`: from the project's folder when it lies in there, else from the graph while at
  most two folders up lead there, else whole. In a graph without a file it is whole until the first save, which settles it. Paths that are
  typed, or already in a file, stay as they are until somebody chooses again.
- **"Save As" into another folder** writes a relative path anew when it would find another file from there, or none (#218); the Java editor leaves
  it. Whole paths stay, and so do those that found nothing before. Neither this nor the first save is a step to undo: the engine's document keeps
  the old paths, also in its steps, and `text()` puts in what became of them.
- **`debug()`** is what the engine did in the last step, and no more: `editor_graphs` compares it with the engine alone.
- **Eyes** (`view/eyes.hpp`): a pose from the character's own eyes, for any view that has one to pose again (graphs, animations).
  `ViewOptions::lens` draws through it, and `ViewportPanel::draw` turns it with the mouse.
- **Parity**: `tests/fixtures/editor/graphs` was written by the Java editor (`GraphStepsFixtureTest`): the same steps give the same bytes,
  and played on the goblin the same numbers. Never record it from here.
- **The panels** are `AnimGraphWorkspace`, `AnimGraphCanvas` and `AnimGraphPanels`, function by function; the canvases were compared with pictures of them and are the
  same to the pixel. Some of it looks odd and is meant to: a parameter that was not touched shows 0 or off, also where the graph's own value plays; while a
  node is chosen the inspector shows it, whatever is chosen in the machine; the line under the states is cut; what the engine refused stays until "ok".
- **Different from there**: the dialogs write relative paths (above, #215), there always whole ones, which are lost on another computer; both editors read both; a
  graph that is open when the project changes looks in the new one; a sample of a blend space stays under the mouse while it is dragged (there the range grows along, faster the more frames there are, and a quick
  move loses it); what is chosen in a machine is forgotten when another one is shown; the canvas is brought into view for the size its panel ends up with (there a
  panel that just opened may keep the zoom of its first frame). Java's wheel moves closer in this preview, so that is no difference here.
- **Without a control**, because the Java editor has none: Ctrl or Shift chooses several nodes or states, one by one or with a frame, and links from an input; Ctrl on a
  problem also shows its node and chooses its state; F brings everything into view, Space plays and pauses.
- **Beyond the Java editor**: masks are made and edited under the slots; a clip's "Start", "Separate X and Y" of a plane, "Mesh space", "First person" and "Reference" of a layer; and with nothing
  chosen the inspector has the graph's name, profile and notify threshold.

## Animations

`AnimationDocument` (`model/animation_document.hpp`) is an `.omanim` with its model and undo history, without a window; `AnimationPlayer` poses it at a
time; `model/animation_keys.hpp` has the rows of a timeline and the operations on the keys chosen in them.

- **Edits** are the engine's operations (`omformat/omanim_author.hpp`) in `edit()`: one step to undo, all of them or none. `state()` is everything a view
  asks each frame.
- **Its model** is the one the clip names: beside it, in the project, or by its name alone anywhere in the project. When there is none the constructor throws
  `ModelWanted`, and the workspace asks. Only an `.omchar` has roles for a clip to address.
- **Saved unchanged, the file keeps its bytes.** Edited, it names its model relative to itself while the two are close. That is no edit.
- **A clip of an asset** (#211): `AnimationWorkspace::open_clip` takes its bytes and a model to fall back to, `active()->clip()` gives them back, the same ones
  when nothing was edited.
- **Parity of the file**: `tests/fixtures/editor/animations` was written by the Java editor (`AnimationStepsFixtureTest`): the same steps give the
  same bytes, and pose the goblin the same. Never record it from here.
- **The screen is the Java editor's** (`AnimationWorkspace`, `AnimationPanels`, `AnimationViewport`): the row above the panels, the nine panels with their titles, texts and
  tooltips, the picture and the row under it, the labels of the steps to undo. The picture's camera is `view/preview_camera.hpp`: its own speeds, which no preference changes. The
  timeline scrolls as one, ruler included. What goes wrong stands over the picture until somebody presses "ok".
- **Mended**: the weight beside "Key weight" stays where it was set (there it jumps back, and only the layer's own weight can be keyed), "New curve" refuses a name that is taken (there
  it begins that curve anew), and "Add range (to end)" takes the payload along (there it leaves it out).
- **A click on a target of the control rig chooses it**, as in other editors; only a drag moves and keys it, and stops what plays. There the click keys it too, and the target jumps to the mouse.
- **Odd there, and so here**: the right button opens the menu of the keys that are chosen and chooses none, and does so
  wherever a row would be, also below or above the panel's edge; joints that stand before their parent in the file are not indented.
- **Different from the Java editor**, with the reason:
  - Several clips can be open, each with its own choices, camera and retarget source; the questions about unsaved ones are `SaveFlow`'s, the file dialogs this editor's own.
  - A clip whose model is not there asks for it, where the Java editor first tried the scene's. Naming the model at a save is no undo step.
  - IK for a bone takes the two bones above it and not the parts between them, which gave limbs that do not bend; the button shows when there are two.
  - A layer's name that is taken is refused; there it changed the mode of the layer that has it.
  - Poles can be dragged in the picture, too, where no target is near. `animation.frame` (F) looks at the whole model. Neither has a control.
  - The space bar after a click into the picture or the timeline only plays; there it pressed what was clicked once more.
  - The words of the parser about a payload that is no JSON, and of `held_at` about an item that cannot be held, are this editor's.

## Textures

`paint/` is the painting without a window, for #9's `tex_*` tools, too. `TextureDocument` is an `.omt` with its layers and undo history, or the texture of a face;
`Painter` is the hand: tools, colour, symmetry and clipboard, which stay the same whatever is in front. The workspace (`app/texture_workspace`) is the Java editor's screen:
its own menu bar, the row of what the tool can be set to, colours (`texture_color`) and tools (`texture_tools`) in fixed columns, the canvas (`texture_canvas`), "Layers",
"Noise Filter" and "Symmetry" (`texture_panels`).

- **The mouse** goes to `Painter::mouse` once a frame, in pixels of the canvas. A tool gets down, drag and up; what it paints goes through a `Surface`, which knows the mask and
  the selection, and into a `Stroke`, one step to undo.
- **Edits** are methods of the document, one step each. Opacity, visibility and names are none, as in the Java editor, but count as changes.
- **What is moved floats** over the layer until Enter; `Painter::show` settles it before another texture comes to the front.
- **Saved unchanged, the file keeps its bytes**, a layer that did not change its PNG, and what this version does not know stays in it. The Java editor dropped that.
- **The face of a model** (`model/face_texture`, `app/face_editing`): "Edit Texture" gives it a material and a picture of its own, one step of the model, and opens that. Strokes are steps of the
  texture; the model has all that was painted since something else was done to it as one step, "Paint Face n". Undoing one brings the other along. While somebody paints, only the picture on the
  graphics card changes (`EditModel::show_picture`). Closing the tab saves the model, as in Java; closing the model closes its faces.
- **`draw_beside`, `draw_footer`** of a `Workspace` are for columns and rows like these, which are no panels and have no place to choose.
- **What plugins add** to its "Tools" menu: `textureActions` of the contract (1.2). Without any there is no such menu, as in Java. The exports of Stonebreak come with #211.
- **Pictures**: 47 states of the canvas (zooms, selections, everything that is moved, scaled, turned or mirrored) are the Java editor's to the pixel, and so are menus and status; what differs in the
  colours, the tools and the panels are edges of round shapes and the thickness of separators.
- **Parity**: `tests/fixtures/editor/textures` was recorded from the Java editor (`TextureStepsFixtureTest`): some 2200 strokes, transforms, filters and edits of layers with a digest of
  every pixel after each, also in the middle of a drag, and 1600 questions about colours, masks, grips and the view. `editor_textures` replays them. Never record them from here.

Kept as Java has it, though it looks odd: undo while something floats leaves it floating; Escape after "Paste" without a move only lets go of the selection; what floats is drawn
over all layers with full strength; adding noise is a step also at strength 0; Shift makes a square of what is scaled; the size "2" of the selection brush is one pixel; the
grid shows only through empty pixels. No outline of the face and no names of the cube net on the canvas: the code was there, but nothing drew it.

Different from the Java editor:
- What was only turned can be confirmed. There Enter did nothing, and the turn was lost.
- Dropped pictures, imported layers and "Merge Down" can be undone. "Merge Down" had no control there; it stands after Java's own entries in the menu of a layer.
- Every change counts as unsaved. There adding, moving or hiding a layer did not, and closing did not ask.
- Undo, Redo, Save, Save As and Preferences are the commands for everything, with their keys. Questions about unsaved textures and the file dialogs are this editor's own.
- What goes wrong when a file is opened, imported or exported is said in the line at the bottom; Java only logged it.
- Undo and redo reach the model from a face and the face from the model; Java's model knew nothing of painting. A face that is deleted or gets another material closes its texture; Java went on
  painting where nobody saw it.
- A click beside the texture, or with the grabber, changes nothing. In Java it made the texture unsaved.
- The line at the left below says what was opened, but not that a dialog was cancelled. "Save Project As..." shows its key.
- "Move" has the delta sign, where Java showed a broken letter; the wheel only zooms, where Java also moved the canvas by two pixels.
- "Exit" in its File menu closes the editor; there it did nothing.
- A noise preview belongs to the texture it was started on, and ends when another one comes to the front.
- Symmetry has no radial mode, though the Java editor's description names one: the program had none.

## Particles

`fx/` is an FX system without a window, for #9's `fx_*` tools, too. `FxDocument` is an `.omfx` with its undo history; `Player` plays it as a game would, on the engine's runtime
(`mason/particles.h`), and `FxView` draws that. The workspace (`app/fx_workspace`) has the Java editor's six panels, function by function: "FX System" with the timeline, "FX Parameters"
and "FX Sprites" (`fx_panels`), "Emitter Stack" (`fx_stack`), "FX Graph" (`fx_graph`) and "FX Preview".

- **Edits** go through the system's JSON and the engine's strict reader, as the Java editor's did: done whole or not at all, one step each, and names stay what refers to things. What is refused
  stands in "FX System" in the reader's words until somebody presses "ok". What one frame changes in an effect is one edit; `seal()` ends a drag.
- **The graph is a draft** (`GraphDraft`): it may have open inputs and circles, and is part of the steps. The module in the document follows whenever the draft compiles. Where nodes lie is kept in the archive
  (`editor/graph-layout.json`).
- **The preview follows without beginning anew**: `Player::show` exchanges the effects that changed and goes on as the new system. Mute, solo, the parameters' "preview" values and the row below the picture
  are no part of the document. Whoever draws a `Player` keeps `particles()` until the next picture: the renderer knows a system by its address.
- **Files**: version 2 opens; of version 1, a library, one effect is chosen and becomes a new document. Pictures lie in the document, or are files beside it.
- **"Export FX..."** (`app/fx_export_window`, rules in `fx/fx_export`): `.omfx`, or a game's own container, which its plugin describes (`fxContainers`, contract 1.3). With a `folder` it is deployed into
  the game's resources; something else that is there is only replaced when somebody says so. `assetSections` for `omfx` are tabs there: what a game keeps in an FX.
- **`FxCatalog`** is what a binding's FX can be (#211): the project's files, the active game's containers, the presets.
- **Parity**: `tests/fixtures/editor/fx` was recorded from the Java editor (`FxStepsFixtureTest`): some 1500 edits with a digest of the document, the draft and the history after each, and 124 stretches of
  playing with every particle's place; `editor_fx` replays them bit for bit (the playing on x86-64 Linux: `sin` differs elsewhere). `export/` has what Stonebreak's exporter made. Never record them from here.
- **Pictures**: the preview is the Java editor's to the last pixel (still particles; orbit, zoom, hard, framed), the panels but for 9 to 80 pixels at edges of letters. The same forty drags and clicks
  in both editors saved the same file.

Kept as Java has it, though it looks odd: a link of the wrong type shows the problem, and the draft goes back to what is in the document; another name for an effect closes its open graph; the trigger of a cue
that names an emitter cannot be changed field by field; the last two texts of "FX Parameters" are cut at the panel's edge.

Different from the Java editor:
- Several systems can be open, each with its choice, preview and graph; a new one takes over how the last was looked at. A preset nobody has touched makes room for the next, as there every one did.
- Questions about unsaved ones, failed saves and the file dialogs are this editor's own. "Embed PNG / OMT..." and "Browse..." offer both types; Java's dialog knew only PNG, and an OMT had to be dropped.
- Undoing back to what was saved is no unsaved change. A file that was not edited keeps its bytes.
- The graph can have several nodes chosen, and links chosen and deleted, as every canvas here.
- Undo and Redo have the keys of the whole editor; Ctrl+Shift+Z is not a second one for Redo.
- An exported container has the same entries as Java's, but is packed by another library. An FX whose id has a dot cannot be exported in either; here the window says why.

## Asset containers

A game's own files for objects (#211), edited in windows over the workspaces, as in the Java editor: "SBO Editor" (720 x 640, one file at a time) and "Export SBO", one of each for every container that a plugin describes
(`assetContainers`, contract 1.5: [plugins.md](../../../docs/plugins.md)). Nothing here knows a game: which tabs there are, what they are called, and which of two shapes "States" has follows from the description. Java had these windows in
Stonebreak's plugin.

- **Without a window**: `src/asset` reads and writes the files (`container`), `AssetDocument` is one with its undo history and its checks, `AssetExport` a new one, `ObjectIndex` the objects of the active game, `Forms` the scripts that draw a
  plugin's sections. For #9's tools, too.
- **The windows** (`app/asset`): `AssetEditors` is all of them for the rest of the editor, `asset_wiring` their commands and entries in "Tools"; `EditorWindow` with a file for each tab (`*_tab.cpp`), `ExportWindow`, `Services` what they share. What Java painted
  is a `Strip` (`strip.hpp`): the bar and the heads of cards are in `chrome`, a plugin's in its script (`form_ui`). A section without a script is drawn from its schema, names at the right (`SchemaEditor::labels_right`).
- **Edits** are `edit(label, key, change)` on a copy of the state, one step each, and typed text is in the document at once. While a widget is held its steps are one.
- **Saving** goes through `SaveFlow` from everywhere, which asks the window first (`SaveFlow::hold`): what cannot be saved brings up its tab with the reason, a number that another object has is asked about. "Save All" goes on with the others and
  names what it left out. What a script fails to write is not said to be saved.
- **Nothing gets lost**: fields nobody described stay, also within states, variants, sounds and FX; a sound or an FX that cannot be read is not shown, but stays in the file (Java dropped it with the next save).
- **Which window a command is for**: the one that has the focus, also while a menu of the main window is open (`InFront`).
- **Opening**: a file of such a type opens in its window from everywhere but the viewer's own browser and what is dropped on its picture (`Editor::look_at`): those show the model. A texture container (`textureContainers`) opens as the `.omt` in it in the
  Texture Editor, and saving that writes the container anew, also from the project browser.
- **Clips**: "Edit in editor" opens a state's clip in the Animation workspace, "From editor" takes the one that is in front there. A clip that names no model gets the state's.
- **For pictures**: `openmason project.omp --with file.sbo --tab States --screenshot a.png`; `openmason model.omo --export sbo --tab States`.
- **Pictures**: 205 of the same clicks in both editors, at the same size: what differs, but for what is listed below, is edges of letters in what is painted.

Kept as Java has it, though it looks odd: the tabs neither wrap nor scroll, so a narrow window cuts them off; the cross only hides an editor, and what is open in it still counts as unsaved; the editor's list of types shows ids, the export's their titles;
a character that does not fit the model is shown and saved all the same (only agents' tools are to refuse it); removing the last state brings back what the file was about when it was opened; a sound that is switched to "Resource" keeps its sample; "Add" with no file chosen leaves a state without one; "Export SBT" always offers the same file name.

Different from the Java editor:
- Undo and Redo, with the keys for everything, while the window has the focus. Undoing back to what was saved is no unsaved change.
- Opening another file, closing the project or the editor asks about unsaved work; Java threw it away. Opening the file that is open only brings its window up.
- A save or an export that is refused goes to the tab with the problem. Java meant to, but its bar put the old tab back in the same frame.
- "Add" beside a dictionary or a connect tag adds what was typed; there it only emptied the field, and Enter alone added.
- An object without a description has none; there it was shown as "null", and saved so.
- A sprite no mesh can be made of keeps the one it had, and the line at the bottom says so.
- Numbers that are not finite are refused; there they were written as a text nobody could read. File dialogs are this editor's own.
- An export is of the model or texture it was opened for; there it took whatever was open when "Export..." was pressed. Several can be open here. A texture is saved first too.
- "Export failed" and problems of clips are said in the window alone, where Java had a line at the bottom besides. Why a file does not open is said.
- "From editor" and "Edit in editor" are about the Animation workspace again, with the tooltips they had before the Java editor lost it.
- Sprites get their mesh with every save and export (agreed on; there an agent's tool made it), and "Neighbour Shapes" offers the states as they are now (agreed on; there those of the last save).
- Two messages of the sound preview have "-" where Java showed a broken character for a dash. Fields have no limit of 64 to 1024 characters.

## Agents

`Agents` (`app/agent`) is what language models have of the editor: tools behind an MCP server at `http://127.0.0.1:7878/mcp` (`--mcp-port`, 0 for none; `--mcp-tools all` lists every tool from the start). Of two editors
only the first has the port; the other has no server and says so in the log.

- **The contract is data**: `agent/tools/<group>.json` has each tool's name, description and schema as they were in the Java editor, `agent/guide` and `agent/knowledge` what `describe_api` and `knowledge` say. `ToolGroup::handle` gives a tool
  its function; one without stops the start, and `editor_agent_server` counts them. A change of a name is a change of the contract.
- **Tools run on threads of the server.** What is open belongs to the editor's: `MainThread::run` does it there, between two frames. A tool that waits for an answer of somebody waits on its own thread.
- **Desks** (`agent/*_desk.hpp`) are the workspaces as tools see them; `app/agent/*_desk.cpp` has the real ones, tests have some without a window. The logic is in `src/agent` and calls the documents that the workspaces edit: a tool call is one step
  in the same history, and somebody sees it. Only the `fx_*` tools have documents of their own, as in Java.
- **Files** go through `FileWriter`: the open project, the game's resources and `~/.openmason/exports`, nothing else, and the policy of the preferences says when the Save Sheet asks. What closes unsaved work asks too (`confirm`).
- **Scripts** (`src/script`) are Lua (`run_lua_script`), which is interim, or batches of operations as JSON (`run_model_ops`), which stay. `openmason --script x.lua --out x.omo` runs one without a window. Python is gone; `describe_api {topic: "scripting"}`
  says how to translate one. "Scripting Editor" in Tools has the same library and the same runs.
- **UI archives on the command line** (`src/uidoc/archive_commands`): `openmason validate | pack | unpack | upgrade | export | import` for `.omui` and `.sbui` files, without a window; one of them alone says what it takes. `unpack` and `pack` are for reviews
  in Git. What they print, write and return is what the Java `UiArchiveTool` did (`editor_uidoc_archives`). A file by one of these six names opens as `./pack`. Different from
  Java: a game's own widgets under their old names are known from the installed plugins (`GameWidgets::of`, what the editor publishes too), read only when a document has a widget the engine does not know.
- **Parity**: `tests/fixtures/editor/agent` holds calls with the Java editor's answers; the `editor_agent_*` tests make them again without a window, in seconds. An answer with a "why" is this editor's own, for a difference below. Never record the others from here. The Java tools are gone; their last source is in the parent of the commit that removed them.

Different from the Java editor's tools:
- A model has one history: the domains model, bone, skin, morph and attach of `undo` step the same one. The block there is at the start is called "New Model".
- `*_open`, `*_new` and `model_import` open beside what is there and ask nobody, since nothing is lost; `discard:true` closes what is in front first. A file that is open already comes to the front with its edits.
- What was changed or undone back to what was saved is not unsaved.
- `*_save` in place refuses for clips, graphs, characters, textures and scenes when another program changed the file, until it gets `overwrite:true`.
- While somebody drags or paints, a tool that would edit the same thing answers "busy".
- An edit that is refused changes nothing at all: Java kept half of a geometry, or lost the shown value of a shape key.
- Previews that an agent drives stand still between its calls, also where somebody sees them, until that somebody clicks, scrolls or types there.
- `viewport_capture` draws the model at the size its view had last. The gizmo in the picture is this editor's.
- Items in a hand go by their files (`stonebreak.held:SB_Sword`); the old names work.
- Scripts: hidden parts keep their geometry in the file; a run that changes nothing is no step; text after the end of a JSON batch is an error.
- glTF and OBJ files cannot be opened as characters; import them as a model.
- `subdivide_edge` splits the edge that was asked for; Java could split one of another part. Parts that touch are one mesh there, as in the window: an edge both have is split in both.
- Weights, shape keys and vertex groups given for a vertex go to all vertices of the part at that point, and the answer counts them. A file has one row for them; Java wrote one vertex, and often lost it with the save.
- `create_part` makes the faces of its shape (a square is one); Java made one of each triangle, except for cubes.
- `model_describe` tells a face's own texture in every part, `scene_list` the model an instance really has; Java took another part's, and the newest model of the same file.
- A blank row of `tex_paint_grid` and `model_face_paint_grid` counts; Java dropped it and moved up those below.
- The Save Sheet's "Choose Different..." is the editor's own file dialog. In the Scripting window the questions come up inside it; in Java they were behind it, where nobody saw them. The summary of a model is counted out there, where Java printed
  addresses of memory.

### Agents and a game's objects

A plugin names the tools (`agentTools`, contract 1.7) and says for each which operation it is: `src/agent/asset_tools` has them, over the containers the tool is about. `asset_catalog` finds an object by its id or file, `asset_digest` reads
the model or picture in it, `asset_lens` tells about them, `asset_exports`, `asset_drafts` and `asset_meshes` write. Words of a game are not in there: names come from the containers' descriptions, and what a game's data looks like to an
agent is told by its scripts (`mason.agent`, beside the forms), whose results the operations send on. Stonebreak's say what the Java tools said, call by call (`tests/editor_agent_assets_test.cpp`).

Different from the Java tools:
- What they called a draft, which nobody saw, is the document in the window. `*_editor_set` is one step to undo; setting what is there already is none and leaves the file saved. What nobody edited is saved as it was read, not written anew.
- An export does not take the place of something unsaved in the window; the answer says so.
- `asset_open` opens its copy beside the other models and asks nobody.
- A sprite gets its mesh with the export.
- `asset_texture_describe` tells the colours as they are; Java read them backwards (alpha for red).
- Of a state's clip the `*_editor_*` tools tell what it says itself (name, length, frames a second, loop); Java said 0 s, and otherwise no more than the state's name.

## The assistant

`assistant::Assistant` (`src/assistant`) sends what somebody writes to a language model (any server with OpenAI's API: `/models`, streamed `/chat/completions`), runs the tools it calls and shows it what
they gave, until it is done. It uses the tool box of the MCP server and has a thread of its own. Its panel (`app/assistant`) is in the Model workspace, its page in the preferences.
- Settings (`assistant.properties`) and chats (`chats/*.json`) below `~/.openmason` are the Java editor's, in its format: both read what the other wrote.
- Which model a server has is asked, never set. `ModelInfo` says how much some of them can hold; "Context override" counts for others.
- What a tool may do without a question goes by its name (`kind_of`): one nobody knows counts as one that changes something.
- `https://` endpoints need OpenSSL when the editor is built (`cmake/MasonHttp.cmake`); without it the panel says so. Release builds leave it out for now (`-DMASON_HTTPS=OFF`; decided in #9).
- `knowledge_search` is there when libalex is (`assistant/libalex.hpp`), from the start of the editor on.
- Its words are painted by Skia's text layout (`mp_paragraph_*` in `mason/paint.h`) on the CPU, as in Java; fenced code and tools are ImGui's, and so ASCII. ICU is left out: where lines may end is in `native/paint/src/text_breaks.cpp`,
  compared with ICU. On Linux an emoji or a Chinese letter comes from the font Fontconfig names, when that library is there.
- Pictures: the panel in 29 states, narrow and wide too, and its page, at one size in both editors. The words differ by one or two steps of 255 at the edges of letters; a few letters of ImGui's by more.

Kept as Java has it, though it looks odd: below 400 pixels "New Chat" covers the context meter; "Stop" ends an answer or declines a question, but not a tool that runs; after
"New Chat" the old turn goes on until its answer ends; when the rounds of tools are used up it says that it asks for a summary, and does not; what was unfolded stays so for the message at that place of the next chat.

Different from the Java editor:
- Every chat has its own file. There one that was opened or compacted while an answer was written could be overwritten with the other.
- The panel keeps following an answer until somebody scrolls up; there a piece that came while a frame was drawn could stop it.
- "-" where Java showed a broken character for a dash, twice.
- A new model is called "New Model", also in what the assistant is told. Reasons of the network are in other words, and a server that is gone has one (there "null").
- With another UI density everything in the panel grows, as elsewhere here; there indents and buttons stayed as they were and "History" was cut off.
- "Full Screen Viewport" hides Rigging too, but the assistant as little as there.

## A canvas of nodes

`NodeCanvas` (`app/node_canvas.hpp`) is for the graphs of animations and particles. It takes a `Picture` each frame and tells what
somebody did: moved, linked, chose, opened, asked for a menu or to remove. It changes nothing itself, so all of that becomes operations
of whatever document it shows. `Style::zoomed` is the look of the FX graph: letters, pins and links shrink with the nodes, a link is pulled off the input it leads to, and all of it
stays in view until somebody moves something. With `Style::Links::pins` links run between pins, with `arrows` from node to node, as between
states. The colours and widths are in `Style` too, at first those of the animation graphs: take the ones of the Java canvas that is ported. Links have ids of
the caller's: when removing one renumbers the others, choose nothing after it. Its geometry is
`view/canvas_view.hpp`, without a window.

The behaviour graphs of UI documents have a canvas of their own over the same geometry, `app/uidoc/graph_canvas.hpp`: in the Java editor nearly everything about them is
different (links that cannot be chosen, Alt to unlink, groups that are chosen as one, comment frames, pins with types and values, a palette where a link ends in nothing,
menus at the press of the button, what the debugger shows), so that a common one would be two in one file.

Tests: `ctest --preset release -R editor`. `editor_core`, `editor_plugins`, `editor_models`, `editor_characters`, `editor_graphs`, `editor_animations`, `editor_meshes`, `editor_scenes`, `editor_textures`, `editor_fx`, `editor_fx_export`, `editor_uidoc_*`, `editor_asset_*` and `editor_agent_*` need no window and
run everywhere; `editor_ui_*` (shell, hub, documents, browser, picking, characters, graphs, animations, models, rigging, scenes, assistant, textures, texture_panels, texture_color, texture_faces, particles, uidoc_*, asset_*) work the real windows without a desktop and are skipped where there
is no OpenGL. Most of them (all but hub, documents, browser, picking and scenes) are too slow for CI, which draws without a GPU: they are labelled `data`, and
`ctest --preset release-data -R editor_ui` runs them. So is `editor_asset_every_file`, which saves every object of the game there is a copy of.
