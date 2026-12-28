# Recorded edits (`java_edits.txt`)

What the Java editing core did, recorded from its last version (OpenMason #6). Two tests replay it: ctest `model_edit` through
`mason/model_edit.h`, and `RecordedEditsTest` (engine-modeling) through `EditableModel`. Never record it from the native core:
it would then only prove that the core agrees with itself. An intended change of behaviour needs its lines worked out by hand,
or a test of its own.

The recording is from before edits reached their part (OpenMason #194): then a mesh edit was lost at the next bake. Both replays
create their model with `MED_EDITS_STAY`, which keeps that, and nothing else may. What happens now: ctest `model_edit_parts`.

`model` starts an empty model. Every other line is an edit, `=`, and the digest of the model after it. Floats are their bits in
hex; parts go by their place in the list.

| edit | arguments |
|---|---|
| `part` | id, shape and size x3 (a line of `java_shapes.txt`), origin x3; its name is `P` and the id's number |
| `place` | part, origin, position, rotation, scale |
| `attach` / `show` / `remove` | part and parent part / part and 0 or 1 / part |
| `vertex` | part, its vertex, position |
| `hold`, `release`, `commit`, `capture`, `restore` | none |
| `move` | n, n vertices, n positions |
| `subdivide` / `split` | vertex, vertex, t / vertex, vertex |
| `delete` / `create` | face / 4 vertices |
| `merge` | the vertex kept, 2 others |
| `scale`, `inset`, `extrude` | 2 faces, factor / amount / offset |
| `map` | face, material, rotation, 1 = draws its own UVs, u0 v0 u1 v1 |
| `take` | 2 render corners, 2 positions |

`java_shapes.txt` holds the parts as the recording had them, because the primitives have changed since (they wind outward now):
shape, size x3, `=`, vertex count, positions, UVs, triangle count, indices, the face of each triangle.

An edit may be one that does not apply; it then changes nothing. Digest: 64-bit FNV-1a over little-endian 32-bit words. Arrays
start with their length; there is none for a missing array, whose length is 0. In order: vertex positions, corner positions,
corner UVs, triangle indices, triangle faces (each an array); the number of mappings and, for each in file order, face,
material, the rectangle (an array of 4), rotation, auto-resize, own UVs; for each part its range (an array of 6) and the
positions of its geometry (an array).
