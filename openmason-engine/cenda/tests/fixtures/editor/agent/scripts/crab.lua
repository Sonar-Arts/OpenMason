

local body = om.box("body", {size={8, 3, 6}, at={0, 3, 0}})
for i = 0, 3 do
  local a = i * math.pi / 2
  om.cylinder("leg" .. i, {size={1, 3, 1}, at={math.cos(a) * 3, 1.5, math.sin(a) * 2}, parent=body})
end
local hump = body:faces("+y"):extrude(1.0)
hump:inset(0.2)
om.material("shell", {tint={220, 80, 40}})
body:faces({facing="+y"}):set_material("shell")
