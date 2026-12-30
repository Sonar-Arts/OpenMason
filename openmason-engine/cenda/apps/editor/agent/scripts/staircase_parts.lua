-- Example: build a staircase from boxes with a loop — the kind of repetitive
-- geometry scripting exists for. One undo entry; delete the parts to revert.

local STEPS = 6          -- number of steps
local RUN = 2.0          -- depth of each step
local RISE = 1.0         -- height of each step
local WIDTH = 6.0        -- stair width

local base = om.box("stairs_base", {size={WIDTH, RISE, RUN}, at={0, RISE / 2, 0}})
for i = 1, STEPS - 1 do
  om.box("stair_step" .. i, {
    size = {WIDTH, RISE, RUN},
    at = {0, RISE / 2 + i * RISE, -i * RUN},
    parent = base,
  })
end

print(om.summary())
