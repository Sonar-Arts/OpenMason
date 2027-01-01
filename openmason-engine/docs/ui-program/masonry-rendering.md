# Shared Masonry rendering (#286, #220)

One set of native looks (`libmason_paint`, Skia) serves the game window, offscreen framebuffers and the CPU raster surface: documents paint
with them, and a game that paints on a canvas itself calls the same ones. Java holds bindings only (#220): no Java draws what the library can.

| Where | Contents |
| --- | --- |
| `mason/paint.h`, "Looks" (`native/paint/src/ui_looks`, `looks_abi.cpp`) | stone, HUD frame and veil, symbols, house texts, badge, button, stat row, vignettes, letterbox |
| `mason/paint.h`, "GL" (`gl_frame.cpp`, `gl_state`) | `mp_gl_context`, `mp_gl_frame` (a frame on a framebuffer), `mp_gl_state` (GL state kept around other work), `mp_draw_gl_texture` |
| `com.openmason.engine.ui.paint` | `Canvas`, `Looks`, `Image`, `Font`, ...: one native call each |
| `com.openmason.engine.ui.masonry` | `MPainter`, `MSymbol`, `MScreenFx` (names of the looks), `MStyle`, `MColor`, `MFonts`, `MasonryUI`, `MasonryEnvironment`, `MKeys`, `MClipboard` |
| `com.openmason.engine.ui.masonry.textures` | `MTexture` (SBT/OMT a game draws itself, composited natively), `MTextureCache` (their owner) |
| `com.openmason.engine.ui.rendering` | `GpuMasonryBackend`, `MasonryBackend`, `UiRenderTarget`, `GlStatePolicy`, `GlStateSnapshot` |

Widgets are document widgets. What a game's HUD still draws by hand (badges, buttons, gauges) are classes of the game over these looks.
`ctest -R 'ui_looks|^paint$'` holds the looks to calls recorded with the Java painters they replaced, and the kept GL state to a GL that only remembers.

## 1. Host services

| Seam | Game | Default |
| --- | --- | --- |
| UI scale `MasonryEnvironment.installUiScale` | `Settings.getInstance()` binds itself on creation | 1 |
| Clipboard `MasonryEnvironment.installClipboard` | the game window's, installed by `Renderer` | process-local |
| Key codes `MKeys` | GLFW values, passed through unchanged | same |
| Resources `MTexture.loadFromResource(path, opener)` | `MTextureRegistry` passes `Class::getResourceAsStream` (JPMS: only the owning module can read its resources) | - |
| Typeface `MasonryBackend.typeface()` | game font, owned by `SkijaUIBackend` | caller-owned |

## 2. Render target contract (`UiRenderTarget`)

- **Units.** Canvas units are framebuffer pixels: (0, 0) is the top-left and `width x height` is the target size.
  Masonry applies its own UI scale. `pixelRatio` is informational, for hosts that map pointer input.
- **Color.** RGBA8, sRGB, **premultiplied** alpha.
- **Origin.** The origin describes how rows are stored:
  - `BOTTOM_LEFT` is the default framebuffer, and a sampler must flip V.
  - `TOP_LEFT` stores rows top-down, exactly like the raster surface: UVs `(0,0)`–`(uvMax)`.
- **Ownership.** A target describes a framebuffer; it does not own it. Whoever creates the framebuffer deletes it,
  after calling the backend's `releaseTargetSurface()`.
- **Constructors.**
  - `gameWindow(w, h, ratio)`: framebuffer 0, `BOTTOM_LEFT`, `RESET_TO_BASELINE`.
  - `offscreen(fbo, w, h, ratio)`: `TOP_LEFT`, `RESTORE`.

## 3. Frames, flush and GL state (`mp_gl_frame`)

Each frame runs in this order:
1. `mp_gl_frame_begin(target)`:
   - captures GL state under the `RESTORE` policy,
   - rebuilds the Skia surface only if the framebuffer, size or origin changed,
   - tells Skia that others used GL since,
   - returns the surface.
2. The draws run. The host clears first; a frame never clears.
3. `mp_gl_frame_end()` flushes, drops the host textures drawn in the frame, then applies the target's policy:
   - `RESTORE` puts back everything `mp_gl_state` holds:
     - program, VAO and buffers, including the element buffer of the caller's VAO (a bind that landed in that
       VAO while it was still current is undone),
     - draw and read framebuffers,
     - viewport and scissor,
     - capabilities (incl. dither, logic op, alpha-to-coverage, polygon offset fill/line),
     - blend equation, function and constant colour; depth configuration; front **and back** stencil
       function, ops and write mask,
     - polygon mode and offset, clear colour,
     - write masks and front face,
     - the 2D texture and sampler of units 0–15,
     - every pack and unpack pixel-store parameter, and the pixel-pack/unpack buffers.

     It never binds framebuffer 0 unless the caller had it bound. Use this policy when ImGui or a viewport pass
     owns the frame.
   - `RESET_TO_BASELINE` is the historical game behaviour that NanoVG and the world pass after the UI rely on
     (`reset_to_baseline` in `gl_state.cpp`). It binds the target's framebuffer, sets the viewport to the target's size and clears
     samplers and 2D bindings on 16 units (the terrain-smear fix), with blend `FUNC_ADD` +
     `SRC_ALPHA/ONE_MINUS_SRC_ALPHA` (constant colour 0), polygon mode `FILL`, and depth, scissor, stencil, cull,
     polygon offset, `FRAMEBUFFER_SRGB` and logic op off; no pixel buffers bound, default pixel-store.
- **Nesting.** `beginFrame`/`endFrame` nest; only the outermost pair opens and flushes. A resize applies only at
  the outermost frame, and a non-positive size (a minimized window) keeps the last size.
- **Exceptions.** Hosts call `endFrame()` in `finally`, so state is restored even when a widget throws. `begin`
  throws before touching GL when uninitialized or already painting.
- **Skia context lifetime.** Skia changes GL state while it creates and destroys its context: in testing it turned
  off a caller's depth test. Creating and destroying a context or frame therefore keeps the caller's state, too.
- **Context loss.** When a GL context is destroyed, call `abandonContext()` first (Skia must not free through a
  dead context), then `initialize(target)` on the new context.
- **Threading.** Everything runs on the thread that owns the GL context. `MTextureCache` lookups are thread-safe.

## 4. Host GL textures in a document (`Canvas.drawTexture`, #282 C1)

Item icons and 3D previews are GL work that must still follow a document's transforms, clips, opacity and paint
order. A host draw provider renders into its own texture in `prepare` (before the frame opens, inside a `GlStateSnapshot`),
then paints it in `draw` with `canvas.drawTexture(texture, w, h, bottomLeftOrigin, src, dst, sampling)`:

- The texture (`GL_TEXTURE_2D`, RGBA8, premultiplied) is wrapped without a copy, once a frame however often it is drawn. Skia never deletes it.
- It must stay as it is until the outermost frame has ended.
- On a raster surface nothing is drawn: there is no GL behind it.
- `bottomLeftOrigin` is true for anything rendered through a GL framebuffer (first row at the bottom).

## 5. Resource lifetime

- **Typeface.** One per backend, shared by every screen. The backend that loaded it closes it on `dispose()`.
- **Fonts.** `MFonts` is per `MasonryUI` (per screen). `MasonryUI.dispose()` closes only that screen's `Font`
  objects, never the typeface.
- **Textures.** `MTextureCache` is the single owner: one decode per key, failures remembered and not retried per
  frame, `release(key)` for reloads. Screens borrow textures and never close them. `disposeAll()` runs on the
  render thread at shutdown.
- **Stone noise.** The stone's speckles are placed on whole pixels (#287). A non-antialiased rect on a
  half-pixel edge rounds one way on a bottom-left target (the game window) and the other way on a top-left one (the
  preview framebuffer). Before the fix, a document's buttons differed by 16 px between the two targets.
  `UiDocumentGlTest` now checks 0 px.
- **SBT/OMT semantics.** These are unchanged: visible layers are composited bottom-up at their opacity, and nearest
  sampling is kept for pixel art. Use integer asset scales, or pixel-snapped destination rects, so the output does
  not depend on the target. At non-integer scales, framebuffers of different heights round texel-boundary ties
  differently (#283).

## 6. Editor preview (`cenda/apps/editor` `src/view/ui_surface`)

Two paths:
- **GPU**: an `mp_gl_frame` on an offscreen framebuffer, `RESTORE`, as the game's. The output is pixel-identical to the game window.
- **Raster** (the panel default): painted on the CPU and uploaded. Use it when the window may be popped out: Mesa/XWayland flickers
  FBO-rendered textures sampled from a shared context, but not uploaded ones.

The painter fills an opaque backdrop first, so ImGui's straight-alpha blend shows the premultiplied frame unchanged. A transparent
preview would need `(ONE, ONE_MINUS_SRC_ALPHA)`; #283 measured the default blend darkening translucent edges by up to 40 levels.
Pointer input is converted apart from drawing (`uidoc/stage.hpp`).

## 7. Evidence

| Check | Result |
| --- | --- |
| Raster gallery, pre- vs post-extraction (10 widgets, a tooltip at 1.5× UI scale, an SBT texture; 320×240) | **0 of 76,800 pixels differ** |
| `MasonryRenderTargetGlTest` (game tests, `-Dstonebreak.ui.gl=true`, NVIDIA, GL 3.3 core): game window vs preview FBO | **0 px** differ |
| Same test: raster reference vs GPU | 3,282 of 40,960 px differ by ≥ 1 level (anti-aliased edges and glyphs), **12 px** by > 24 levels |
| Orientation, premultiplied alpha, clip, overlay order | pass |
| `RESTORE` policy: caller's framebuffer, program, viewport, scissor, samplers, textures, blend, pixel-store | unchanged |
| `RESET_TO_BASELINE` | framebuffer 0, samplers cleared, unit 0 active, depth off, blend on |
| 7 preview sizes × 3 rounds of resize, then close | no GL errors, every framebuffer and texture deleted |
| Two screens on one backend, close one | the other still renders text and textures |
| GL context destroyed and recreated | same frame, 0 px differ |
| In-game HUD (autoworld screenshot, same seed) before and after | identical hearts, item icons, slots and text |

## 8. Not done here

- Moving the remaining game screens onto documents (#287 onward). Their Masonry calls now go through the engine.
- A GPU-path toggle for the game: the game keeps `RESET_TO_BASELINE`. Switching it to `RESTORE` should wait for a
  capture comparison of every screen.
- AMD/Intel driver coverage and the multi-viewport pop-out on Mesa (#283 handed these over). The raster path
  exists for that case, but it has not been verified on those drivers here.
