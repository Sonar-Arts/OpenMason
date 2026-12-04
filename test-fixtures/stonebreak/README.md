# Stonebreak test fixture

A frozen copy of part of Stonebreak's game resources (`stonebreak-game/src/main/resources`:
`sbo/`, `sbe/`, `ui/`, `fonts/Minecraft.ttf`) taken at Sonar-Arts/Stonebreak `544224cd`, when Open
Mason moved out of the Stonebreak repository (Stonebreak #388).

Tool tests use it as a real game's asset tree (`TestGameTargets.stonebreak()`, `GameUiFixtures`),
and `engine-voxel`'s `SBOPlanarGeometryTest` reads the shipped SBO blocks. It is test data only.
Nothing ships from here and it is never synced with the game automatically. Refresh it on purpose
when a test needs newer assets, and update the commit above.

2026-12-04: every model in it was moved onto the OMO 1.10 cube face numbering (face 0 = the -Z front,
1 = +Z back) with `relabel_front_face_ids.py` (OM project SB_AssetTools): face ids 0 and 1 swapped,
version raised to 1.10, container checksums recomputed. Geometry, UVs and materials are unchanged.
The pre-relabel workbench model is frozen for `FrontFaceRelabelParityTest`
(`engine-voxel/src/test/resources/stamp/SB_Workbench-model-pre-1.10.omo.frozen`).
