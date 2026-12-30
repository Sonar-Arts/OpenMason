-- The `om` module: what scripts say in Lua, told to the host as ops (op_batch.hpp) and a few questions. Nothing is decided here that another
-- language would have to decide again: this file only checks what was given, and turns names and tables into what the host reads.
--
-- Runs once in a fresh state, before the script, and hands out `om`, `print`, `require` and __run.

local host, traceback = __host, __cenda_traceback
__host, __cenda_traceback = nil, nil
local running, concat = coroutine.running, table.concat

-- ---- Errors: {message, hint, line} with the line of the script, wherever it went wrong

local OmError = { __name = "OmError", __tostring = function(e) return e.message end }
OmError.__index = OmError

local function script_line()
  return tonumber(traceback(running(), ""):match("script%.lua:(%d+):"))
end
local function fail(message, hint)
  error(setmetatable({ message = message, hint = hint, line = script_line() }, OmError), 0)
end

-- The host answers {value} or {error, hint}.
local function call(name, arguments)
  local answer = host(name, arguments or {})
  if answer.error then fail(answer.error, answer.hint) end
  return answer.value
end

-- ---- What is given

local Part, Faces, Clip, Texture, Ref = {}, {}, {}, {}, {}
local null = setmetatable({}, { __tostring = function() return "om.null" end })
local empty_list = setmetatable({}, { __tostring = function() return "om.list" end })

local function is(value, class) return getmetatable(value) == class end
local function name_of(part) return is(part, Part) and part.name or part end
local function sorted(names)
  local out = {}
  for name in pairs(names) do if name:sub(1, 1) ~= "_" then out[#out + 1] = name end end
  table.sort(out)
  return concat(out, ", ")
end

-- The options of a call, by name: om.box("a", {size = {1, 2, 3}}).
local function options(of, given, known)
  if given == nil then return {} end
  if type(given) ~= "table" or getmetatable(given) then
    fail(of .. " takes its options as a table, got a " .. type(given), "write " .. of .. "(..., {" .. known:match("^[%w_]+") .. " = ...}); it knows " .. known)
  end
  for key in pairs(given) do
    if type(key) ~= "string" then fail(of .. " takes its options by name", "write {" .. known:match("^[%w_]+") .. " = ...}; it knows " .. known) end
    if not (", " .. known .. ","):find(", " .. key .. ",", 1, true) then fail(of .. " has no option '" .. key .. "'", "it knows " .. known) end
  end
  return given
end

-- {x, y, z}, {x = .., y = .., z = ..} or one number for all three. `missing`: of an axis that is not named.
local function vector(value, what, missing)
  if value == nil then return nil end
  if type(value) == "number" then return { value, value, value } end
  if type(value) ~= "table" then fail(what .. " needs {x, y, z}, got a " .. type(value)) end
  if value.x or value.y or value.z then return { value.x or missing or 0, value.y or missing or 0, value.z or missing or 0 } end
  if #value ~= 3 then fail(what .. " needs 3 components {x, y, z}, got " .. #value) end
  for i = 1, 3 do
    if type(value[i]) ~= "number" then fail(what .. " needs 3 numbers {x, y, z}, got a " .. type(value[i])) end
  end
  return { value[1], value[2], value[3] }
end
-- f(1, 2, 3), f({1, 2, 3}) or f({y = 45}).
local function xyz(x, y, z, what)
  if type(x) == "table" then return vector(x, what) end
  return vector({ x or 0, y or 0, z or 0 }, what)
end

local function color(value)
  if type(value) ~= "table" then fail("a color is {r, g, b} or {r, g, b, a}, 0..255, got a " .. type(value)) end
  if #value ~= 3 and #value ~= 4 then fail("color needs {r, g, b} or {r, g, b, a}, got " .. #value .. " components") end
  return { value[1], value[2], value[3], value[4] or 255 }
end
local function maybe_color(value) if value ~= nil then return color(value) end end

-- {{x, y, {r, g, b}}, ...}, {{x, y, r, g, b, a}, ...} or x, y, r, g, b, a after each other.
local function pixels(all)
  if type(all) ~= "table" then fail("pixels are a list, got a " .. type(all)) end
  if type(all[1]) == "number" then
    if #all % 6 ~= 0 then fail("flat pixel list needs 6 ints per pixel: x,y,r,g,b,a") end
    return all
  end
  local out = {}
  for _, p in ipairs(all) do
    local c
    if #p == 3 then c = color(p[3]) elseif #p == 6 then c = { p[3], p[4], p[5], p[6] } else fail("each pixel is {x, y, {r, g, b, a}} or {x, y, r, g, b, a}") end
    for _, v in ipairs({ p[1], p[2], c[1], c[2], c[3], c[4] }) do out[#out + 1] = v end
  end
  return out
end

local function noise_fields(of, generator, given, fields)
  if type(generator) == "table" then generator, given = nil, generator end
  for key, value in pairs(options(of, given, "seed, strength, scale, gradient, blur, octaves, spread, edge_softness")) do fields[key] = value end
  fields.generator = generator or "simplex"
  return fields
end

-- What objects can do. A slip in a name is told at once, and so is a "." where a ":" belongs.
local function class(methods, what, properties, new_value)
  methods.__name = "om." .. what
  methods.__index = function(object, key)
    if properties and properties[key] then return properties[key](object) end
    local method = methods[key]
    if type(key) ~= "string" or key:sub(1, 1) == "_" then return nil end
    if method == nil then fail("a " .. what .. " has no '" .. key .. "'", "it has " .. sorted(methods)) end
    return function(self, ...)
      if not is(self, methods) then fail(key .. " is called with a colon", "write " .. what .. ":" .. key .. "(...)") end
      return method(self, ...)
    end
  end
  methods.__newindex = new_value or function(_, key) fail("a " .. what .. " has no '" .. tostring(key) .. "' to set") end
end
-- What modules can do: om.canvas.fill(..) and om.canvas:fill(..) are the same.
local function module(functions, what)
  local out, plain = {}, {}
  for name, f in pairs(functions) do
    plain[name] = function(first, ...)
      if rawequal(first, out) then return f(...) end
      return f(first, ...)
    end
  end
  return setmetatable(out, {
    __index = function(_, key) return plain[key] or fail(what .. " has no '" .. tostring(key) .. "'", "it has " .. sorted(functions)) end,
    __newindex = function(_, key) fail(what .. "." .. tostring(key) .. " cannot be set") end,
    __tostring = function() return what end,
  })
end

-- ---- Faces of a part. What makes some returns them, so calls chain: p:faces("+y"):extrude(1.5):inset(0.4)

local function selection(part, ids) return setmetatable({ _part = part, _ids = ids }, Faces) end

function Faces:extrude(offset) return selection(self.part, call("extrude_faces", { part = self.part.name, faces = self.ids, offset = offset })) end
function Faces:inset(amount) return selection(self.part, call("inset_faces", { part = self.part.name, faces = self.ids, amount = amount })) end
function Faces:scale(factor, pivot)
  if type(pivot) == "table" and pivot.pivot then pivot = pivot.pivot end
  call("scale_faces", { part = self.part.name, faces = self.ids, factor = factor, pivot = vector(pivot, "pivot") })
  return self
end
function Faces:delete() call("delete_faces", { part = self.part.name, faces = self.ids }) end
function Faces:set_material(name)
  call("set_face_material", { part = self.part.name, faces = self.ids, material = name })
  return self
end
function Faces:set_uv(region, rotation)
  if type(rotation) == "table" then rotation = options("set_uv", rotation, "rotation").rotation end
  call("set_face_uv", { part = self.part.name, faces = self.ids, region = region, rotation = rotation or 0 })
  return self
end
function Faces:__len() return #self._ids end
function Faces:__tostring() return "<faces [" .. concat(self._ids, ", ") .. "] of '" .. self._part.name .. "'>" end
class(Faces, "face selection", { part = function(f) return rawget(f, "_part") end, ids = function(f) return rawget(f, "_ids") end })
do
  local by_name = Faces.__index
  Faces.__index = function(f, key)  -- ipairs(faces)
    if type(key) == "number" then return rawget(f, "_ids")[key] end
    return by_name(f, key)
  end
end

-- ---- Parts. All that changes one returns it

local function part_called(name) return setmetatable({ _name = name }, Part) end

function Part:move(x, y, z)
  call("translate", { part = self.name, delta = xyz(x, y, z, "move delta") })
  return self
end
function Part:rotate(x, y, z)
  call("rotate", { part = self.name, delta = xyz(x, y, z, "rotation delta") })
  return self
end
function Part:scale(x, y, z)  -- one number: of all three
  local by = y == nil and z == nil and vector(x, "scale", 1) or vector({ x or 1, y or 1, z or 1 }, "scale")
  call("scale", { part = self.name, factors = by })
  return self
end
function Part:set_position(x, y, z)
  call("set_transform", { part = self.name, position = xyz(x, y, z, "position") })
  return self
end
function Part:set_rotation(x, y, z)
  call("set_transform", { part = self.name, rotation = xyz(x, y, z, "rotation") })
  return self
end
function Part:set_origin(x, y, z)  -- what it turns and scales about
  call("set_transform", { part = self.name, origin = xyz(x, y, z, "origin") })
  return self
end
function Part:set_parent(parent)
  call("set_parent", { part = self.name, parent = name_of(parent) })
  return self
end
function Part:rename(name)
  call("rename_part", { part = self.name, name = name })
  rawset(self, "_name", name)
  return self
end
function Part:duplicate(name, given)
  call("duplicate_part", { part = self.name, name = name, offset = vector(options("duplicate", given, "offset").offset, "offset") })
  return part_called(name)
end
function Part:delete() call("remove_part", { part = self.name }) end
function Part:hide()
  call("set_visibility", { part = self.name, visible = false })
  return self
end
function Part:show()
  call("set_visibility", { part = self.name, visible = true })
  return self
end
-- Nothing: all of them. "+y" or {facing = "+y"}: by direction (+x/-x/+y/-y/+z/-z/up/down/north/south/east/west). A number or a list: these.
function Part:faces(which)
  if type(which) == "string" then which = { facing = which } end
  if which == nil then
    local all = {}
    for i = 1, call("info", { part = self.name }).faces do all[i] = i - 1 end
    return selection(self, all)
  elseif type(which) == "number" then
    return selection(self, { which })
  elseif type(which) ~= "table" then
    fail("faces takes {facing = \"+y\"}, a number or a list of numbers, got a " .. type(which))
  elseif is(which, Faces) then
    return selection(self, which.ids)
  elseif next(which) ~= nil and #which == 0 then
    return selection(self, call("facing", { part = self.name, direction = options("faces", which, "facing").facing }))
  end
  return selection(self, which)
end
function Part:subdivide_edge(a, b, t)  -- the new vertex
  if type(t) == "table" then t = options("subdivide_edge", t, "t").t end
  return call("subdivide_edge", { part = self.name, v_a = a, v_b = b, t = t or 0.5 })
end
function Part:vertex(index) return call("vertex", { part = self.name, index = index }) end
function Part:vertex_count() return call("info", { part = self.name }).verts end
function Part:set_vertex(index, position)
  call("move_vertices", { part = self.name, vertices = { index }, xyz = vector(position, "position") or fail("position is required"), absolute = true })
  return self
end
function Part:move_vertices(indices, delta)
  call("move_vertices", { part = self.name, vertices = indices, xyz = vector(delta, "delta") or fail("delta is required"), absolute = false })
  return self
end
-- vertices: x, y, z after each other; triangles: three vertices each; faces: one number a triangle.
function Part:set_geometry(vertices, triangles, given)
  local o = options("set_geometry", given, "faces, tex_coords")
  call("set_geometry", { part = self.name, vertices = vertices, indices = triangles, tex_coords = o.tex_coords, triangle_to_face_id = o.faces })
  return self
end
function Part:info() return call("info", { part = self.name }) end
function Part:__tostring()
  local i = self:info()
  return ("<part '%s': %d verts, %d faces>"):format(self.name, i.verts, i.faces)
end
class(Part, "part", { name = function(p) return rawget(p, "_name") end, parent = function() return nil end }, function(p, key, value)
  if key ~= "parent" then fail("a part has no '" .. tostring(key) .. "' to set", "it has parent; for the rest there are set_position, set_rotation, rename, ...") end
  call("set_parent", { part = p.name, parent = name_of(value) })
end)

-- ---- Clips. Keys leave out what stays as the part is now, or as the bone is at rest

function Clip:key(joint, time, given)
  local o = options("key", given, "position, rotation, scale, easing")
  call("anim_key", { clip = self.name, part = name_of(joint), time = time, position = vector(o.position, "position"), rotation = vector(o.rotation, "rotation"),
                     scale = vector(o.scale, "scale", 1), easing = o.easing })
  return self
end
function Clip:layer(given)
  local o, mask = options("layer", given, "type, mask, fade_in, fade_out, priority")
  if o.mask then
    mask = {}
    for i, joint in ipairs(o.mask) do mask[i] = name_of(joint) end
  end
  call("anim_layer", { clip = self.name, type = o.type, mask = mask, fade_in = o.fade_in, fade_out = o.fade_out, priority = o.priority })
  return self
end
function Clip:save(path)
  call("anim_save", { clip = self.name, path = path })
  return self
end
function Clip:info() return call("anim_info", { clip = self.name }) end
function Clip:__tostring()
  local i = self:info()
  return ("<clip '%s': %.2fs, %d tracks, %d keys>"):format(self.name, i.duration, i.tracks, i.keyframes)
end
class(Clip, "clip", { name = function(c) return rawget(c, "_name") end })

local anim = module({
  clip = function(name, given)
    local o = options("om.anim.clip", given, "duration, fps, loop")
    call("anim_clip", { name = name, duration = o.duration or 1.0, fps = o.fps or 30, loop = o.loop ~= false })
    return setmetatable({ _name = name }, Clip)
  end,
}, "om.anim")

-- ---- Textures of faces

local function texture_of(part, face) return setmetatable({ _part = part, _face = face }, Texture) end
local function on_texture(op)
  return function(t, fields)
    fields.part, fields.face = t.part, t.face
    call(op, fields)
    return t
  end
end
local fill, rect, line = on_texture("texture_fill"), on_texture("texture_rect"), on_texture("texture_line")
local flood, set_pixels = on_texture("texture_flood"), on_texture("texture_set_pixels")
local noise, resize = on_texture("texture_noise"), on_texture("texture_resize")

function Texture:fill(c, given) return fill(self, { color = color(c), rect = options("fill", given, "rect").rect }) end
function Texture:rect(x, y, w, h, c, given) return rect(self, { rect = { x, y, w, h }, color = color(c), filled = options("rect", given, "filled").filled }) end
function Texture:line(x0, y0, x1, y1, c) return line(self, { from = { x0, y0 }, to = { x1, y1 }, color = color(c) }) end
function Texture:flood(x, y, c) return flood(self, { at = { x, y }, color = color(c) }) end
function Texture:set_pixels(all) return set_pixels(self, { pixels = pixels(all) }) end
function Texture:noise(generator, given) return noise(self, noise_fields("noise", generator, given, {})) end
function Texture:resize(w, h) return resize(self, { size = { w, h } }) end
function Texture:get_region(x, y, w, h) return call("texture_region", { part = self.part, face = self.face, rect = { x, y, w, h } }) end
function Texture:info() return call("texture_info", { part = self.part, face = self.face }) end
function Texture:__tostring()
  local i = self:info()
  if not i.mapped then return ("<texture: face %d of '%s' (none yet)>"):format(self.face, self.part) end
  return ("<texture '%s': %dx%d on face %d of '%s'>"):format(i.materialName, i.width, i.height, self.face, self.part)
end
class(Texture, "texture", { part = function(t) return rawget(t, "_part") end, face = function(t) return rawget(t, "_face") end })

local function create_texture(faces, given)  -- one, and one material, for all of the faces
  if not is(faces, Faces) then fail("om.tex.create needs faces of a part", "e.g. om.tex.create(p:faces(\"+z\"), {size = {16, 16}})") end
  local o = options("om.tex.create", given, "size, color, name")
  local size = type(o.size) == "number" and { o.size, o.size } or o.size or { 16, 16 }
  call("texture_create", { part = faces.part.name, faces = faces.ids, size = size, color = color(o.color or { 255, 255, 255, 255 }), name = o.name })
  return texture_of(faces.part.name, faces.ids[1])
end
Faces.texture = create_texture

local tex = module({ create = create_texture, of = function(part, face) return texture_of(name_of(part), face) end }, "om.tex")

-- ---- The texture that is open in the Texture Editor

local canvas
local function on_canvas(op, fields)
  call(op, fields)
  return canvas
end
canvas = module({
  set_pixels = function(all) return on_canvas("canvas_set_pixels", { pixels = pixels(all) }) end,
  fill = function(c, given) return on_canvas("canvas_fill", { color = color(c), rect = options("om.canvas.fill", given, "rect").rect }) end,
  rect = function(x, y, w, h, c, given)
    return on_canvas("canvas_rect", { rect = { x, y, w, h }, color = color(c), filled = options("om.canvas.rect", given, "filled").filled })
  end,
  ellipse = function(x, y, w, h, c, given)
    return on_canvas("canvas_ellipse", { rect = { x, y, w, h }, color = color(c), filled = options("om.canvas.ellipse", given, "filled").filled ~= false })
  end,
  line = function(x0, y0, x1, y1, c) return on_canvas("canvas_line", { from = { x0, y0 }, to = { x1, y1 }, color = color(c) }) end,
  flood = function(x, y, c) return on_canvas("canvas_flood", { at = { x, y }, color = color(c) }) end,
  noise = function(generator, given) return on_canvas("canvas_noise", noise_fields("om.canvas.noise", generator, given, {})) end,
  outline = function(given)
    local o = options("om.canvas.outline", given, "inside, color")
    return on_canvas("canvas_outline", { inside = o.inside, color = maybe_color(o.color) })
  end,
  paint_grid = function(rows, legend, given)
    local o, glyphs = options("om.canvas.paint_grid", given, "x, y, clear_dots"), {}
    if type(legend) ~= "table" then fail("legend is required: {glyph = color}") end
    for glyph, c in pairs(legend) do
      if type(c) ~= "string" then
        c = color(c)
        c = ("%d,%d,%d,%d"):format(c[1] // 1, c[2] // 1, c[3] // 1, c[4] // 1)
      end
      glyphs[tostring(glyph)] = c
    end
    return on_canvas("canvas_paint_grid", { rows = rows, legend = glyphs, x = o.x or 0, y = o.y or 0, clear_dots = o.clear_dots })
  end,
  add_layer = function(name) return on_canvas("canvas_add_layer", { name = name }) end,
  remove_layer = function(index) return on_canvas("canvas_remove_layer", { index = index }) end,
  set_layer = function(index, given)
    local o = options("om.canvas.set_layer", given, "active, visible, name, opacity")
    return on_canvas("canvas_set_layer", { index = index, active = o.active, visible = o.visible, name = o.name, opacity = o.opacity })
  end,
  move_layer = function(index, to) return on_canvas("canvas_move_layer", { from = index, to = to }) end,
  duplicate_layer = function(index) return on_canvas("canvas_duplicate_layer", { index = index }) end,
  merge_down = function(index) return on_canvas("canvas_merge_down", { index = index }) end,
  export = function(path) return on_canvas("canvas_export_png", { path = path }) end,
  describe = function(given)
    local o = options("om.canvas.describe", given, "layer, rect, tolerance, max_colors, rle, hex")
    return call("canvas_describe", { layer = o.layer, rect = o.rect, tolerance = o.tolerance or 0, max_colors = o.max_colors or 72, rle = o.rle, hex = o.hex })
  end,
  info = function() return call("canvas_info") end,
  layers = function() return call("canvas_layers") end,
  get_region = function(x, y, w, h) return call("canvas_region", { rect = { x, y, w, h } }) end,
}, "om.canvas")

-- ---- UI documents: the ops of ui_ops, one a call

function Ref:inner(path) return setmetatable({ _key = self._key .. "/" .. path }, Ref) end  -- an element inside a component
function Ref:__tostring() return self._key end
Ref.__index = Ref
Ref.__name = "om.UiRef"

-- What a Lua table cannot say goes as a word the host knows.
local function wire(value)
  if type(value) ~= "table" then return value end
  if rawequal(value, null) then return "\0null" end
  if rawequal(value, empty_list) then return "\0list" end
  if is(value, Ref) then return value._key end
  local out = {}
  for key, v in pairs(value) do out[key] = wire(v) end
  return out
end

local ui_functions, made_elements = {}, 0
local function queue(op, fields)
  fields.op = op
  call("ui_queue", { op = wire(fields) })
end
local function queue_made(op, fields)
  if fields.as == nil then
    made_elements = made_elements + 1
    fields.as = "_e" .. made_elements
  end
  queue(op, fields)
  return setmetatable({ _key = "$" .. fields.as }, Ref)
end
-- om.ui.<op>(<the fields in `named`, in this order>, {the others}).
local function ui_op(op, named, makes)
  ui_functions[op] = function(...)
    local given, fields, count = { ... }, {}, select("#", ...)
    if count > #named + 1 then fail("om.ui." .. op .. " takes " .. concat(named, ", ") .. (#named > 0 and ", " or "") .. "{options}", "the other fields go into the table by their names") end
    local more = given[#named + 1]
    if more ~= nil and (type(more) ~= "table" or getmetatable(more)) then fail("om.ui." .. op .. " takes its other fields as a table, got a " .. type(more)) end
    for key, value in pairs(more or {}) do fields[key] = value end
    for i, name in ipairs(named) do
      if given[i] == nil then fail("om.ui." .. op .. " needs " .. name) end
      fields[name] = given[i]
    end
    return (makes and queue_made or queue)(op, fields)
  end
end
ui_op("create", { "type" }, true)
ui_op("add_instance", { "component" }, true)
ui_op("duplicate", { "keys" }, true)
ui_op("wrap", { "keys", "type" }, true)
for op, named in pairs({
  delete = "keys", move = "keys", reorder = "key", rename = "key name", set_prop = "keys prop value", clear_prop = "keys prop", set_style = "keys style",
  set_classes = "keys", set_data_source = "key path", bind = "key target path", unbind = "key target", set_param = "key param value", reset_override = "keys",
  set_display_name = "name", set_host_api = "id version", set_provider = "id version", add_sheet = "id", attach_sheet = "id", move_sheet = "id delta",
  add_rule = "sheet selector", set_rule = "sheet rule", remove_rule = "sheet rule", move_rule = "sheet rule delta", set_token = "sheet name value",
  set_script = "id source", set_code_behind = "module", put_clip = "clip", remove_clip = "id", put_state_machine = "machine", remove_state_machine = "id",
  put_graph = "graph", remove_graph = "id", add_dependency = "", set_dependency = "id", remove_dependency = "id", embed_dependency = "id",
  refresh_dependency = "id", extract_dependency = "id", relink_dependency = "id path", put_sprite_sheet = "", set_component_param = "name type",
  remove_component_param = "name", set_component_event = "name", remove_component_event = "name", set_component_slot = "name host", remove_component_slot = "name",
}) do
  local fields = {}
  for name in named:gmatch("%S+") do fields[#fields + 1] = name end
  ui_op(op, fields)
end
function ui_functions.add_rule(sheet, selector, style, more)
  local fields = { sheet = sheet, selector = selector, style = style }
  for key, value in pairs(more or {}) do fields[key] = value end
  queue("add_rule", fields)
end
function ui_functions.attach_sheet(id, attached) queue("attach_sheet", { id = id, attached = attached ~= false }) end
function ui_functions.clear_style(keys, properties)
  queue("clear_style", { keys = keys, properties = type(properties) == "string" and { properties } or properties })
end
for _, op in ipairs({ "set_host_api", "set_provider" }) do
  ui_functions[op] = function(id, version, optional) queue(op, { id = id, version = version == nil and null or version, optional = optional or false }) end
end
function ui_functions.op(op)  -- any of them, as ui_ops takes it
  local fields = {}
  for key, value in pairs(op) do fields[key] = value end
  if fields.as ~= nil then return queue_made(op.op, fields) end
  queue(op.op, fields)
end
function ui_functions.use(document) call("ui_use", { document = document }) end
function ui_functions.label(text) call("ui_label", { text = text }) end
function ui_functions.pending() return call("ui_pending") end
-- These see the document as it is before the queued ops.
function ui_functions.documents() return call("ui_read", { what = "documents" }) end
function ui_functions.tree(given) return call("ui_read", { what = "tree", flag = options("om.ui.tree", given, "internals").internals or false }) end
function ui_functions.get(key, given) return call("ui_read", { what = "get", key = tostring(key), flag = options("om.ui.get", given, "computed").computed or false }) end
local ui = module(ui_functions, "om.ui")

-- ---- om

local HELP = [==[
om — Open Mason scripting in Lua (Y-up, degrees, sizes = full extents)
     A name first, options in a table: om.box("body", {size={8,4,6}}). Methods with a colon: p:move(0,1,0). Faces and vertices count from 0.
Create:   body = om.box("body", {size={8,4,6}, at={0,4,0}})     -- also cylinder/sphere/cone/
          om.cylinder("leg", {size={1,3,1}, rotate={0,0,15}, parent=body})   -- pyramid/plane/wedge/torus/hemisphere/cross/sprite
Parts:    p = om.part("body"); om.parts(); p:info(); p:delete(); p:rename("torso")
          p:duplicate("leg2", {offset={-6,0,0}}); om.mirror(p, {axis="x"})
Move:     p:move(0,1,0)  p:rotate({y=45})  p:scale(1.5)  p:set_position(...)
          p:set_rotation(...)  p:set_origin(...)  p.parent = other
Faces:    top = p:faces("+y")            -- +x/-x/+y/-y/+z/-z/up/down/north/south/east/west
          p:faces({0,2})                 -- by part-local index
          sides = top:extrude(1.5)       -- returns the NEW side faces
          sides:inset(0.4):scale(0.8); sides:delete()
Verts:    p:subdivide_edge(0, 1, 0.5); p:set_vertex(3, {4,5,3}); p:vertex(3)
          p:move_vertices({0,1}, {0,0.5,0}); p:set_geometry(verts, tris, {faces={...}})
Material: om.material("shell", {tint={255,120,40}}); top:set_material("shell")
          top:set_uv({0,0,0.5,0.5}, 90)
Texture:  t = om.tex.create(p:faces("+z"), {size={16,16}, color={200,120,60}})
          t:fill(c, {rect={x,y,w,h}}); t:rect(x,y,w,h,c,{filled=true}); t:line(x0,y0,x1,y1,c)
          t:flood(x,y,c); t:set_pixels({{x,y,{r,g,b,a}},...}); t:noise("simplex", {seed=7})
          t:resize(32,32); t:get_region(0,0,4,4); om.tex.of(p, 3)   -- live viewport only
Canvas:   om.canvas.fill(c); om.canvas.rect/ellipse/line/flood/set_pixels/noise/outline(...)  -- texture editor
          om.canvas.paint_grid({"..AA..", ".ABBA."}, {A="#3a2a1a", B={210,160,90}}, {x=4, y=2})
          om.canvas.add_layer("shade"); om.canvas.set_layer(1, {active=true, opacity=0.5})
          om.canvas.duplicate_layer(1); om.canvas.move_layer(2, 0); om.canvas.merge_down(1)
          om.canvas.describe({layer=-1, tolerance=24}).grid   -- glyph grid + legend, no vision needed
          om.canvas.layers(); om.canvas.info(); om.canvas.export("/abs/out.png")
Query:    om.summary()  ->  {totals={...}, bbox={{..},{..}}, parts={...}}    -- print shows tables as JSON
Animate:  c = om.anim.clip("idle", {duration=2.0, fps=30, loop=true})
          c:key(body, 0.0)                      -- omitted pose = part's current transform
          c:key("elbow_l", 0.5, {rotation={0,0,40}})   -- bones key too (rest values by default)
          c:key(body, 1.0, {position={0,0.5,0}, easing="ease_in_out"})
          c:layer({type="overlay", mask={arm_l, arm_r}, priority=1})
          c:save("idle.omanim")                 -- written only if the script succeeds
Loops:    for i = 0, 3 do om.box("leg"..i, {at={math.cos(i*math.pi/2)*3, 1, math.sin(i*math.pi/2)*3}}) end
UI docs:  p = om.ui.create("Box", {name="panel", style={width=400, ["row-gap"]=12}})   -- active UI document
          t = om.ui.create("Label", {parent=p, props={text="Paused"}, classes={"title"}})
          b = om.ui.add_instance("mygame:ui/components/stone_button", {parent=p})
          om.ui.set_prop(b:inner("label"), "text", "Resume")     -- inside an instance = override
          om.ui.add_sheet("hud"); om.ui.add_rule("hud", "#panel", {["background-color"]="#203040"})
          om.ui.tree(); om.ui.get("panel"); om.ui.use("mygame:ui/hud")   -- one undo step on success
          om.ui.add_dependency({path="UI/mygame/ui/textures/panel.sbt"})     -- + put_graph/put_state_machine
          om.null removes a value (a style, a rule's transition); om.list is an empty list
]==]

local functions = {}
for name, shape in pairs({ box = "cube", cube = "cube", cylinder = "cylinder", sphere = "sphere", cone = "cone", pyramid = "pyramid", plane = "pane",
                           wedge = "wedge", torus = "torus", hemisphere = "hemisphere", cross = "cross", sprite = "sprite" }) do
  functions[name] = function(called, given)
    if type(called) ~= "string" then fail("om." .. name .. " needs a name first", "e.g. om." .. name .. "(\"body\", {size = {1, 1, 1}})") end
    local o = options("om." .. name, given, "size, at, rotate, parent")
    call("create_part", { shape = shape, name = called, size = vector(o.size, "size", 1) or { 1, 1, 1 }, position = vector(o.at, "at"), rotation = vector(o.rotate, "rotate"),
                          parent = name_of(o.parent) })
    return part_called(called)
  end
end
function functions.part(name)
  return part_called(call("info", { part = name_of(name) }).name)
end
function functions.parts()
  local out = {}
  for i, name in ipairs(call("part_names")) do out[i] = part_called(name) end
  return out
end
function functions.mirror(source, axis, name)
  if type(axis) == "table" then
    local o = options("om.mirror", axis, "axis, name")
    axis, name = o.axis, o.name
  end
  return part_called(call("mirror_part", { part = name_of(source), axis = axis or "x", name = name }))
end
function functions.material(name, given)
  local o = options("om.material", given, "tint, emissive, layer")
  call("define_material", { name = name, tint = maybe_color(o.tint), emissive = o.emissive, layer = o.layer })
  return name
end
function functions.summary() return call("summary") end
function functions.help() return HELP end

om = module(functions, "om")
do
  local known, find = getmetatable(om), getmetatable(om).__index
  local constants = { anim = anim, tex = tex, canvas = canvas, ui = ui, math = math, null = null, list = empty_list, HELP = HELP, OmError = OmError }
  known.__index = function(t, key)
    local constant = constants[key]
    if constant ~= nil then return constant end
    return find(t, key)
  end
end

-- ---- The rest of the script's world

function print(...)
  local words = {}
  for i = 1, select("#", ...) do
    local value = select(i, ...)
    if type(value) == "table" and not getmetatable(value) then  -- as JSON, where it can be said so
      local told, text = pcall(call, "json", { value = value })
      words[i] = told and text or tostring(value)
    else
      words[i] = tostring(value)
    end
  end
  host("print", { text = concat(words, "\t") .. "\n" })
end

function require(name)
  if name == "om" then return om end
  fail("there is no module '" .. tostring(name) .. "'", "the sandbox has Lua's math, string, table, utf8 and coroutine plus `om`; no filesystem, network, or other modules")
end

function __run(source)
  local script, syntax = load(source, "=script.lua", "t", _G)
  if not script then
    local line, why = syntax:match("^script%.lua:(%d+): (.*)$")
    local python = source:find("^%s*import%s") or source:find("\n%s*import%s") or source:find("\n?%s*from%s+om%s+import") or source:find("\n%s*def%s+[%w_]+%(")
    return { error = why or syntax, line = tonumber(line),
             hint = python and "this looks like Python; scripts are Lua now — describe_api topic scripting shows how to translate one" or nil }
  end
  local ok, problem = xpcall(script, function(e)
    if is(e, OmError) then return { error = e.message, hint = e.hint, line = e.line } end
    local text = type(e) == "string" and e or type(e) == "table" and not getmetatable(e) and type(e.message) == "string" and e.message or tostring(e)
    local line, why = text:match("^script%.lua:(%d+): (.*)$")
    return { error = why or text:gsub("^mason:%d+: ", ""), line = tonumber(line) or script_line() }
  end)
  if ok then return {} end
  if type(problem) == "table" then return problem end
  return { error = tostring(problem), hint = tostring(problem):find("memory") and "a script may use 256 MB" or nil }  -- too late for the function above
end
