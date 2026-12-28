# The Open Mason editor in C++

The shell of OpenMason #7: window, docking, project hub, preferences, plugin host, and the first workspace, a model viewer. The
other workspaces are ported one by one (#8); until then the Java editor (`openmason-tool`) stays the one to work with. Both use
the same projects, plugins folder, plugin settings and `~/.openmason/config.properties`, side by side.

```
cmake --preset editor && cmake --build --preset editor --parallel
build/release/apps/editor/openmason [project.omp | model]        # --help lists the rest
```

GLFW needs the X11 and Wayland development files on Linux (`xorg-dev libwayland-dev libxkbcommon-dev`). Without the preset
only the core is built.

| Folder | What | Knows |
|---|---|---|
| `src/core` | values and JSON, files, settings, commands and keys, themes, projects | nothing else |
| `src/plugin` | manifest, schemas, game targets, script logic, the host ([contract](../../../docs/plugins.md)) | core |
| `src/model` | `.omo` and containers to something drawable, a template's models | core, plugin, the engine |
| `src/view` | camera, viewport (the engine's own passes and shaders) | model, OpenGL |
| `src/app` | window, ImGui, workspaces, hub, viewer, preferences | everything |

- **The picture is the engine's.** The viewer draws through `mmd_*` with the shaders in `engine-core`, and loads models by
  `EntityModelLoader`'s rules. `EditorShellParityGlTest` (openmason-tool, `-Dopenmason.editor.parity=true`) holds it to the
  engine's renderer, pixel for pixel.
- **An `.omp` keeps what this editor does not know**: it is changed in its JSON, never rebuilt.
- **A workspace** derives from `Workspace`, is registered with `Workspaces`, and docks every panel it has in `build_layout`.
  Panels or places changed: raise its `layout_version`.
- **On Linux it runs on X11** (XWayland), because a Wayland program may not place the windows panels are dragged into;
  `OPENMASON_WINDOW_SYSTEM` overrides. NVIDIA's threaded dispatch is off (`app/window.cpp` says why).
- **Text ImGui draws is ASCII.** Tab bars with menus go inside a `RightClickGuard`.

Tests: `ctest --preset release -R editor`. `editor_core`, `editor_plugins` and `editor_models` need no window and run
everywhere; `editor_ui` works the real windows without a desktop and is skipped where there is no OpenGL.
