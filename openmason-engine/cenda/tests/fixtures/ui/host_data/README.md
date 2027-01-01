# trace.bin

What the Java `UiHost` answered to random operations before it became native (OpenMason #220), replayed by ctest `ui_host_data`:
`[types of cells, types of lists, actions, [[sources, [[operation, answer, events, problems, sources that changed]]]]]`, in the encoding of `mason/lua_host.h`.

The Java host is gone, so everything in here that was not changed on purpose is the proof of parity. Changed on purpose, 2026-12-30:

| Steps (scenario/step) | Why |
|---|---|
| 3/16, 6/11, 7/17, 9/15, 10/16, 12/19, 13/16, 16/19, 18/19, 22/14, 24/22, 28/18, 31/22; after them in the same scenario 6/12, 10/17, 13/21, 18/20 | A `move` with a bad target is refused and changes nothing. It took the item out of the list first, then threw. |
| 34/18 | A document changes a source while it hears of a change of that source: the others hear both in the order they were made. They heard the newer one first, and the older edits then did not fit their list. |

An intended change is accepted with `MASON_UI_REFREEZE=<new file> build/release/tests/ui_host_data`: it lists every step that differs and writes the recording anew. Read the
list, only what the change is about may be on it, then replace `trace.bin` and add the steps here.
