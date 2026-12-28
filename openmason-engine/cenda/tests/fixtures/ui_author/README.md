# What the Java authoring code did (OpenMason #201)

Recorded before it was removed; `ui_author_*_test.cpp` replay it. The `*Recorder.java` beside each recording made it. They need
that code: check out commit 3022bb7f, build `engine-ui`, and run them with it on the class path (the graph and asset ones
use classes of its tests too). They write a zip's content or JSON; the format one writes `recorded.tsv`.

Never record from the native code. An intended change of behaviour is edited into the recording, or allowed for in the test with a comment
that says why.
