-- Example: paint a checkerboard texture on the +z faces of a new part.
-- Run with a model loaded (live viewport). One undo entry; safe to try.

-- A flat panel to paint on.
local panel = om.box("checker_panel", {size={8, 8, 1}, at={0, 4, 0}})

-- One shared 16x16 texture across the selected faces.
local t = om.tex.create(panel:faces("+z"), {size={16, 16}, color={40, 40, 48}})

-- Checkerboard: fill alternating 2x2 cells.
local LIGHT = {215, 205, 180}
for y = 0, 14, 2 do
  for x = 0, 14, 2 do
    if (x // 2 + y // 2) % 2 == 0 then
      t:rect(x, y, 2, 2, LIGHT, {filled=true})
    end
  end
end

print(om.summary())
