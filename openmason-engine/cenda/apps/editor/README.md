# The Open Mason editor in C++

The shell of OpenMason #7: window, docking, project hub, preferences, plugin host, and the first workspace, a model viewer; and
what every editing workspace needs (#199): documents, undo, saving, picking, gizmos, the project browser. Workspaces
are ported one by one (#8), and the Java editor (`openmason-tool`) loses each that is here: so far Character (#202). It stays
the one to work with for the others. Both use
the same projects, plugins folder, plugin settings and `~/.openmason/config.properties`, side by side.

```
cmake --preset editor && cmake --build --preset editor --parallel
build/release/apps/editor/openmason [project.omp | model]        # --help lists the rest
```

GLFW needs the X11 and Wayland development files on Linux (`xorg-dev libwayland-dev libxkbcommon-dev`). Without the preset
only the core is built.

| Folder | What | Knows |
|---|---|---|
| `src/core` | values and JSON, files, settings, commands and keys, themes, projects, documents and histories | nothing else |
| `src/plugin` | manifest, schemas, file types, game targets, their files, script logic, the host ([contract](../../../docs/plugins.md)) | core |
| `src/model` | `.omo` and containers to something drawable, characters, a template's models, the engine's own histories | core, plugin, the engine |
| `src/view` | camera, viewport (the engine's own passes and shaders), picking, gizmo, a character's joints and sockets | model, OpenGL |
| `src/app` | window, ImGui, workspaces, save prompts, project browser, hub, viewer, characters, preferences | everything |

- **The picture is the engine's.** The viewer draws through `mmd_*` with the shaders in `engine-core`, and loads models by
  `EntityModelLoader`'s rules. `EditorShellParityGlTest` (openmason-tool, `-Dopenmason.editor.parity=true`) holds it to the
  engine's renderer, pixel for pixel.
- **An `.omp` keeps what this editor does not know**: it is changed in its JSON, never rebuilt.
- **A workspace** derives from `Workspace`, is registered with `Workspaces`, and docks every panel it has in `build_layout`.
  Several in one place: `Workspaces::dock_tabs` keeps their order. Panels or places changed: raise its `layout_version`.
- **On Linux it runs on X11** (XWayland), because a Wayland program may not place the windows panels are dragged into;
  `OPENMASON_WINDOW_SYSTEM` overrides. NVIDIA's threaded dispatch is off (`app/window.cpp` says why).
- **Text ImGui draws is ASCII.** Tab bars with menus go inside a `RightClickGuard`.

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
  the open dialog and the command line all go through `Editor::open_path`. The viewer has every model container nobody else took.
- **3D view.** `ViewportPanel::draw` does camera, gizmo (`Hold`) and clicks. `Viewport::shapes()` takes lines and shapes for the next
  picture (`mdd_*`), `pick` answers a click, `hover` the mouse without waiting. A mesh that is edited brings its own `PickTable`.
- **Gizmo.** The Java editor's to the last bit, with two differences: its middle scale box works (there it moves nothing), and turns and
  scales can be snapped. `gizmo_drags.txt` is recorded from Java (`GizmoDragFixtureTest`), never from here.
- **Session.** `save_session` / `restore_session` with the fields of the Java editor (`ProjectFile::scene`, `session`, `model`). Give
  `WorkspaceInfo::session` the Java workspace's name. What a project says of workspaces that are not here yet stays.
- **Thumbnails.** `ProjectBrowser::thumbnails().set_maker(type, ...)` for a file type with a picture of its own. UI documents have
  none until their formats are native (#201).

## Characters

`CharacterDocument` (`model/character_document.hpp`) is an `.omchar` with its model, profile and undo history, without a window. Opened
with a model instead, it is a new character for that. Animations and graphs load their models through it (#203, #204).

- **Edits** are the engine's `cc_char_*` setters inside `edit()`: one step to undo, and none when one of them is refused.
- **`state()`** is everything a view asks each frame, worked out once an edit. Keep the pointer while drawing: it does not change.
- **A pose of your own**: `Scene::skin` (here the overlay's, the reference pose). `draw_character` adds joints, chains and sockets.
- **The model's path** is written relative to the file while at most two folders up lead there. That is no edit.
- **Parity**: `tests/fixtures/editor/characters` was written by the Java editor (`CharacterStepsFixtureTest`), and the same steps give the
  same bytes here. Never record it from here.

Tests: `ctest --preset release -R editor`. `editor_core`, `editor_plugins`, `editor_models` and `editor_characters` need no window and
run everywhere; `editor_ui_*` (shell, documents, browser, picking, characters) work the real windows without a desktop and are skipped where there
is no OpenGL.
