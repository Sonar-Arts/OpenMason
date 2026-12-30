

local b = om.box("b", {size=2}) local s = om.sphere("s", {at={4,0,0}, rotate={0,10,0}}) local c = om.cube("c", {size={1,2,3}, parent="b"})
for _, n in ipairs({"cone","pyramid","plane","wedge","torus","hemisphere","cross","sprite"}) do om[n](n, {at={0,0,#n}}) end
b:move(1,2,3):move({0.5,0,0}):move({y=2}):rotate({y=45}):rotate(10,0,0):scale(1.5):scale(1,2,1):scale(1.5, nil, 2)
c:set_position(1,2,3):set_rotation({x=5}):set_origin({0,1,0}); c.parent = s; s:set_parent(b); c:hide(); c:show()
local d = c:duplicate("d", {offset={1,0,0}}) local e = d:duplicate("e") local m = om.mirror(e, {axis="x"}) local m2 = om.mirror("e", "z", "m2") m2:rename("m3") m:delete()
local f = b:faces({0,2}) local f2 = b:faces(3) local n = f2:extrude(0.5) print(#n, n, n)
n:inset(0.1):scale(0.8); f:scale(1.2, {0,0,0}); b:faces("up"):delete()
print(b:subdivide_edge(0,1), b:subdivide_edge(0,1,0.25), b:vertex(0), b:vertex_count())
b:set_vertex(0, {1.5,1.5,1.5}):move_vertices({1,2},{0,0.1,0}):move_vertices({3}, 0.1)
om.box("g"):set_geometry({0,0,0,1,0,0,1,1,0,0,1,0},{0,1,2,2,3,0},{faces={0,0}}) om.box("h"):set_geometry({0,0,0,1,0,0,1,1,0},{0,1,2},{tex_coords={0,0,1,0,1,1}})
om.material("x"); om.material("y", {tint={1,2,3}, emissive=true, layer="translucent"}); om.material("z", {tint={1,2,3,4}})

local names = {} for _, p in ipairs(om.parts()) do names[#names+1] = p.name end
print(om.part("b"), names, b:info().faces)
