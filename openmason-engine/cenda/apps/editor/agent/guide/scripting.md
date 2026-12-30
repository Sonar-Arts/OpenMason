# Scripting (the preferred way to build models)

`run_lua_script` executes sandboxed Lua with the `om` API. One call =
one undo entry; a failed script rolls back completely. Loops + math produce
clean symmetric geometry that would take dozens of single-tool calls.

```lua
local body = om.box("body", {size={8, 3, 6}, at={0, 3, 0}})
for i = 0, 3 do                          -- radial/legged symmetry via loops
  local a = i * math.pi / 2
  om.cylinder("leg" .. i, {size={1, 3, 1},
              at={math.cos(a) * 3, 1.5, math.sin(a) * 2}, parent=body})
end

local hump = body:faces("+y"):extrude(1.0)   -- returns the NEW side faces
hump:inset(0.2)
om.material("shell", {tint={220, 80, 40}})
body:faces("+y"):set_material("shell")
print(om.summary())                      -- stdout comes back in the result
```

How it is written: a name first and options by name in a table; methods with a
colon (`p:move(0, 1, 0)`); vectors and colours are lists (`{0, 1, 0}`). Face and
vertex numbers are the model's and count from 0; Lua's own lists count from 1.
`print` shows tables as JSON.

## API sketch (print(om.help()) for the full cheatsheet)
- Create: `om.box/cylinder/sphere/cone/pyramid/plane/wedge/torus/hemisphere/
  cross/sprite(name, {size={x,y,z}, at={x,y,z}, rotate={x,y,z}, parent=p})`
- Parts: `om.part(name)`, `om.parts()`, `p:move/rotate/scale` (deltas, chainable;
  `p:rotate({y=45})`), `p:set_position/set_rotation/set_origin`,
  `p:duplicate(name, {offset=..})`, `om.mirror(p, {axis="x"})` (winding-safe
  symmetric limbs), `p.parent = other`, `p:delete()`
- Faces: `p:faces("+y")` or `p:faces({ids})` → `:extrude(d)`, `:inset(a)`,
  `:scale(f)`, `:delete()`, `:set_material(name)`, `:set_uv({u0,v0,u1,v1}, rotation)`
- Vertices: `p:subdivide_edge(a, b, t)`, `p:set_vertex(i, pos)`, `p:vertex(i)`,
  `p:set_geometry(verts, tris, {faces={...}})` (any custom shape)
- Materials: `om.material(name, {tint={r,g,b}, emissive=false})` — data-level;
  pixels are painted with `om.tex` (below) or the face-texture tools.
- Face textures: `t = om.tex.create(p:faces("+z"), {size={16,16},
  color={200,120,60}})` — ONE shared material+texture for the selection;
  chain `t:fill/rect/line/flood/set_pixels/noise/resize/get_region/info`;
  `om.tex.of(part, face)` for existing textures; `sel:texture({...})` shorthand.
  LIVE viewport only — headless runs get a teaching error (author data-level
  materials/UVs instead). Pixel edits flush to the GPU immediately, yet the
  run is still ONE model undo entry; a failed script rolls back painted
  pixels and script-created textures too.
- Canvas: `om.canvas.fill/rect/ellipse/line/flood/set_pixels/noise/outline/paint_grid` paint the texture
  editor's ACTIVE layer (honors the shape mask + active selection); layers via
  `add_layer(name)`, `remove_layer(i)`, `set_layer(i, {active/visible/name/
  opacity})`, `move_layer(i, to)`, `duplicate_layer(i)`, `merge_down(i)`;
  reads: `info()/layers()/get_region(...)` and `describe({layer=-1, tolerance=24,
  rle=, hex=})` — glyph grid + legend + symmetry/orphan stats, no vision needed
  (no `layer`: the active one, `-1` composite). Requires the texture
  editor window to be OPEN (live-only; teaching error otherwise).
  `om.canvas.export("/abs/out.png")` is DEFERRED like `c:save`: absolute path
  required, validated now, written only if the whole script succeeds, and
  listed in the result's files.
- Animation: `c = om.anim.clip("idle", {duration=2.0, fps=30, loop=true})`;
  `c:key(joint, t, {position=…, rotation=…, scale=…, easing="ease_in_out"})` —
  a joint is a part OR a bone; omitted components come from the part's current
  transform / the bone's rest values; `c:layer({type="overlay", mask={joints}})`;
  `c:save("idle.omanim")`. Clips are DETACHED (they never touch the Animation
  tab); files are written only if the whole script succeeds. Live runs need
  an absolute save path — open the result with `anim_open`.
- Query: `om.summary()`, `p:info()`, `c:info()`
- UI documents (`om.ui`, live tool only): `p = om.ui.create("Box", {name="panel",
  style={width=400}})`, `om.ui.create("Label", {parent=p, props={text="Hi"}})`,
  `b = om.ui.add_instance(component_id, {parent=p})`, `om.ui.set_prop(b:inner("label"),
  "text", "Go")` (override; `om.null` removes a value, `om.list` is an empty list), `set_style/set_classes/bind/add_rule/set_token/...` — the
  `ui_ops` ops as methods. Queued and validated per call; applied to the active UI
  document (or `om.ui.use(doc)`) as ONE undo step when the script succeeds.
  Reads (`om.ui.tree()`, `om.ui.get(key)`) see the document before the queued ops.

## Undo: two histories
Model edits (parts, geometry, `om.tex` pixels) are ONE entry in the model
history; `om.canvas` edits are ONE entry in the texture editor's OWN history.
A mixed script produces one entry in each — `undo {domain:"model"}` AND
`undo {domain:"texture"}` are both needed to fully revert it. `om.ui` edits are one
step in the UI document's own History (`ui_undo`).

## texture_* / canvas_* ops (JSON twin)
- `texture_create {part, faces, size:[w,h], color?, name?}` (faces: [ids] /
  {"facing"} / {"ref"})
- `texture_set_pixels {part, face, pixels:[x,y,r,g,b,a,...]}`
- `texture_fill {part, face, color, rect?}` · `texture_rect {part, face,
  rect, color, filled?}` · `texture_line {part, face, from, to, color}` ·
  `texture_flood {part, face, at, color}`
- `texture_noise {part, face, generator:simplex|value|white, seed?, strength?,
  scale?, gradient?, blur?, octaves?, spread?, edge_softness?}`
- `texture_resize {part, face, size:[w,h]}`
- `canvas_set_pixels {pixels}` · `canvas_fill {color, rect?}` ·
  `canvas_rect {rect, color, filled?}` · `canvas_line {from, to, color}` ·
  `canvas_flood {at, color}` · `canvas_noise {generator, ...same knobs}` ·
  `canvas_ellipse {rect, color, filled?}` · `canvas_outline {inside?, color?}` ·
  `canvas_paint_grid {rows, legend, x?, y?, clear_dots?}`
- `canvas_add_layer {name}` · `canvas_remove_layer {index}` ·
  `canvas_set_layer {index, active?, visible?, name?, opacity?}` ·
  `canvas_move_layer {from, to}` · `canvas_duplicate_layer {index}` ·
  `canvas_merge_down {index}` ·
  `canvas_export_png {path}` (deferred, absolute)

## Sandbox & limits
Lua's math, string, table, utf8 and coroutine plus `om` — no files, network,
modules or threads; 256 MB of memory. Default timeout 30 s; runs block the editor
thread, so keep scripts short. Errors return a short message + line number + hint.
`pcall` catches a failed command: the error has `message`, `hint` and `line`.

`run_model_ops` is the declarative twin (JSON `{"ops":[...]}`, validated fully
before executing; `validate_model_ops` dry-runs it). `include_trace:true` on a
Lua run returns the equivalent JSON ops for replay/audit.

Without an editor: `openmason --script x.lua --out x.omo` (or `x.json`; `--validate`,
`--timeout`, `--trace`, `--json`) runs a script on an empty model and writes that.

## Python scripts from before
Scripts used to be Python. That is over: `.py` files are still listed and read, but
neither run nor saved. Two ways on:
- **JSON op batch** — the format that stays. Best for what only lists steps: an old
  run with `include_trace:true` is one already.
- **Lua** — the same `om` API, for loops and math. It is an interim language: the
  scripting language to come is C#, over the same commands. Keep in Lua what you
  still work on, and as a batch what has to last.

| Python | Lua |
|---|---|
| `import om, math` | nothing: `om` and `math` are there |
| `om.box("b", size=(8,4,6), at=(0,4,0))` | `om.box("b", {size={8,4,6}, at={0,4,0}})` |
| `p.move(0,1,0)`, `p.rotate(y=45)` | `p:move(0,1,0)`, `p:rotate({y=45})` |
| `p.faces(facing="+y")`, `p.faces([0,2])` | `p:faces("+y")`, `p:faces({0,2})` |
| `p.name`, `p.parent = body` | the same |
| `t.rect(x, y, 2, 2, c, filled=True)` | `t:rect(x, y, 2, 2, c, {filled=true})` |
| `om.canvas.fill(c, rect=(0,0,4,4))` | `om.canvas.fill(c, {rect={0,0,4,4}})` |
| `om.ui.create("Box", parent=p, as_="x")` | `om.ui.create("Box", {parent=p, as="x"})` |
| `None`, `True`, `!=`, `# note` | `nil` (in UI values `om.null`), `true`, `~=`, `-- note` |
| `for i in range(4):` | `for i = 0, 3 do ... end` |
| `for p in om.parts():` | `for _, p in ipairs(om.parts()) do ... end` |
| `f"leg{i}"` | `"leg" .. i` or `("leg%d"):format(i)` |
| `v[0]`, `len(v)`, `v.append(x)` | `v[1]`, `#v`, `v[#v+1] = x` |
| `x // 2`, `x ** 2`, `a if c else b` | `x // 2`, `x ^ 2`, `c and a or b` |
| `try: ... except om.OmError as e:` | `local ok, e = pcall(function() ... end)` |

## Script library + Scripting window
Scripts persist in `~/.openmason/scripts/` and are shared between MCP,
the assistant, and the in-tool Scripting window (Tools > Scripting Editor):
- `script_list` — user scripts + bundled read-only examples
- `script_read {name}` / `script_save {name, source, overwrite?}` /
  `script_delete {name}` (examples refuse deletion)
- `scripting_open_window {script?}` — open the window, optionally pre-loading
  a saved script for the user to see/edit
Check `script_list` before writing a script that may already exist; save
anything reusable.
