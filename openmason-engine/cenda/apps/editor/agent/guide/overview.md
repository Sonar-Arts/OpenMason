# Open Mason MCP — Overview

Open Mason edits voxel-game models (.omo): named **parts** (primitive shapes with
transforms, optionally parented into a hierarchy) whose faces carry per-face
textures. Optional **bones** (the skeleton: they pose parts parented to them
and skinned vertices), per-vertex **skin weights**, and **attachment sockets**
(mount points for other models).

## Conventions
- **Y-up**, right-handed. north = -Z, south = +Z, east = +X, west = -X.
- Rotations are **Euler XYZ in degrees**. Sizes are full extents in model units.
- Parts are addressed by **name or id** everywhere (`id_or_name`). Names are
  case-sensitive; keep them unique.
- Face/vertex/edge indices are **part-local** (0-based). Get them from
  `part_mesh`, or select faces by direction in scripts (`p:faces("+y")`).
- A part's transform: `origin` (pivot) → scale → rotate → `position`.

## Workflow
1. `model_summary` — orient yourself (parts, counts, bbox, bones, sockets).
2. **Multi-step edits: use `run_lua_script`** (the `om` API — loops and math
   beat many single calls; see topic `scripting`) or `run_model_ops` (JSON).
   One call = one undo entry, atomic rollback on failure.
3. Single tweaks: the per-domain tools (`part_transform`, `scale_faces`, ...).
   Mutations return terse acks; pass `verbose:true` when you need full state.
4. `viewport_capture` - see the model. Aim first with `viewport_camera_frame`
   (parts/bone/box/point + view preset front/back/left/right/top/bottom/
   three_quarter; models face -Z) or `viewport_camera_set`; hide the gizmo
   with `viewport_gizmo {visible:false}`; mark places with
   `viewport_debug_draw` (lines, boxes, spheres). All view-only (no undo).
   No vision? `model_face_describe` / `tex_describe` render pixels as a
   glyph grid with legend + symmetry/orphan stats.

## Finding tools
Only the core tools are listed up front. `tool_catalog` lists the other groups
(and profiles like `modeling`, `texturing`, `rigging`, `animating`);
`tools_enable {groups:[...]}` lists a group's tools in this session
(`tools_disable` drops them). For a single tool: `tool_search {query}` finds it
(`schemas:true` for its arguments) and `tool_call {name, arguments}` calls it
without listing it.

## Undo domains
`undo` / `redo` take a `domain`: model (default — parts, geometry, face
textures, bones, skin weights, shape keys, vertex groups, sockets; a whole
script run is one step), texture (texture editor), anim. A model has ONE
history: bone, skin, morph and attach step that same one.

## Topics
`parts`, `face_textures`, `bones`, `skinning`, `attachments`, `animation`, `scripting`,
`texture_editor` (summon/drive the layered editor; text pixel art via
`tex_describe`/`tex_paint_grid` for vision-less reading), `recipes`,
`particles` (FX systems / particle effects: `fx_*` tools, .omfx v2)
