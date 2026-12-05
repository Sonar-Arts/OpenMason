# sprite_mesh fixtures

`pre_minus_z_front.txt`: outputs of `co_sprite_mesh_build` frozen on 2026-12-04 from the mesher as it was BEFORE the
picture front moved from +Z to -Z (Open Mason's model standard). Never regenerate it from the current mesher: the
ctest `sprite_mesh` (`test_frozen_half_turn`) checks that the current mesher, with origin_x and center_z negated,
produces exactly these outputs turned half a turn about +Y (positions and normals x -> -x, z -> -z; UVs, indices,
face ids, quad directions and texel rectangles identical). The format is described at the top of
`tests/sprite_mesh_test.cpp`.
