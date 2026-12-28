# Recorded Model workspace edits
`start.omo` is two Java-made cubes; floats are eight hex digits of their bits, and parts/faces/vertices use their current native numbers.
| line | arguments |
|---|---|
| `add`, `transform`, `model` | shape, id, name, size x3, origin x3 / part place, 12 transform floats / 9 model-transform floats |
| `parent`, `show`, `lock`, `duplicate`, `merge`, `remove`, `rename` | child and parent places (`-` = root) / part and 0 or 1 / source place and new id / places, new id, name / part place / part place and new name |
| `extrude`, `inset`, `subdivide`, `split` | face and amount / face and amount / two vertices and t / two vertices |
| `delete`, `create`, `mergev`, `scale` | face / vertex list and material / kept vertex and other vertices / face list and factor |
| `drag` | vertex, new position x3, render corners, their new positions x3 per corner |
| `material` | id, name, layer, emissive, tint bits, base-colour RGBA floats; no picture entries |
| `map`, `unmap`, `whole` | face, material, rectangle x4, rotation, auto-resize / face / face list and material |
| `shade`, `auto`, `sharp`, `clearsharp` | face list and smooth flag / part place, face list, angle / part place, six edge floats, sharp flag / part place |
| `open`, `save` | file name / file name; saves are checkpoints, not undo steps |
Selections are deterministic (first usable face/quad and its first edge); Java's random duplicate/merge ids are written into the lines.
