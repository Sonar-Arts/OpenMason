# Recorded Rigging workspace edits
What the Java rigging pane made of bones, sockets, skin weights, shape keys and vertex groups; `RigStepsFixtureTest` writes and replays them (record: `-Dopenmason.rigging.record=true`).
`start.omo`: seven parts (0 `body` cylinder, 1 `head` sphere, 2 `arm-l`, 3 `arm-r`, 4 `leg-l`, 5 `leg-r` cubes, 6 `hat` cone under bone `b-head`) and six bones (`b-leg-l` and `b-leg-r` under part `body`); the legs share a seam.
Mesh lines are those of `../meshes/README.md`. Floats are eight hex digits of their bits; a **part** is its place in the list, a **bone** and a **socket** its id; a **node** is `bone:<id>`, `part:<place>` or `-` (nothing); **rows** are `place:v,v,..;place:v,..` with the part's own vertices, or `-`.
A line may end in ` = result`, what the pane's call gave back: `ok`, `refused` (nothing changed, except by `bone-bind`), or a number.

| line | arguments |
|---|---|
| `bone-add`, `bone-delete`, `bone-rename` | id, name (`*` = left blank: `bone_<count + 1>`), parent node, endpoint 0 1 0 / id / id and name |
| `bone-set` | id, origin x3, position x3, rotation x3 (degrees), endpoint x3 |
| `bone-parent` | id, node; refused for itself and for bones below it |
| `bone-bind` | bone, part: the part dropped on the bone. Endpoint to the part's pivot, part position 0, then the parent; `refused` = it hung there already, the first two are done all the same |
| `socket-add` | id, part or `-`; at the part's pivot, named `socket_<count + 1>` |
| `socket-face` | id, face; at its centre, +Z along its normal, named `socket_face_<face>`, then `_2`, `_3` |
| `socket-set`, `socket-parent`, `socket-rename`, `socket-delete` | id, position x3, rotation x3, scale x3 / id, part or `-` / id, name / id |
| `skin-auto` | parts, bones, falloff (0 = rigid), min weight, max influences (0 = all); = vertices weighted |
| `skin-normalize`, `skin-clear`, `skin-prune` | parts / parts / parts, min weight; = weighted vertices / vertices cleared / influences removed |
| `skin-mirror` | parts, axis 0 to 2, sign of the side copied from, tolerance; = vertices written |
| `skin-paint` | centre x3 (model space), radius, joint node, `add` `subtract` `replace` `smooth`, strength; one dab on every visible part; = vertices changed |
| `key-begin`, `key-cancel` | starts a capture / ends it, the moves stay |
| `key-capture`, `key-replace` | name: the moves since become a key (`.001` when the name is taken) / the rows of the key of that name; the basis goes back into the parts; = its name, its rows |
| `key-rename`, `key-default`, `key-range`, `key-move`, `key-remove` | name, new name / name, value / name, min, max (the default is clamped into them) / name, new place / name |
| `group-add`, `group-assign`, `group-unassign` | name, weight, rows / name, weight, rows; = rows written / name, rows; = rows removed |
| `group-rename`, `group-move`, `group-remove` | name, new name / name, new place / name |
| `open`, `save` | file name / file name; a save changes nothing, also in the middle of a capture |

After every line the stores are brought up to date with the parts, as the open pane does each frame. `reopen` opens files it saved: weights just loaded have no known vertex positions, so the first edit that changes a part's vertex count drops that part's weights, unless something baked or painted before it.
`mirror_names.txt`: a joint name, a tab, its partner's name for mirroring (`-` = none).
