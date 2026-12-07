# Native UI sharpness

## What the original interface is made of

Read from `game/assets/XUIFrontEnd/*.xzp` with `tools/localization/crackdown_text.py`:

- 464 KiB of `.xur` scenes (`XUIB`): layout, figures (vector paths and fills) and text elements.
- 861 PNG textures (825 RGBA), 33 MB: buttons (`subbuttonTest*.png`, 183x53), tab brackets (570x22, 919x22), menu bars
  (1280x101 to 1920x121), panel backgrounds (`*-bg*.png`, up to 993x492), frames, glows and scanlines.
- Text is drawn from `Crackdown_Font.dds` atlases (BC3), not from vector fonts.

The textures are authored at about one pixel per pixel of the 1280x720 canvas. A 183x53 button shown at 2560x1440 has
half the texels it needs, so bilinear magnification cannot restore detail: that part of the blur is in the source art.
Figures are rasterized by the XUI runtime at the render target's resolution and are as sharp as that target.

## What the session log now records

Every line starts with `NATIVE_UI_HD` and is kept in Minimal logs:

- `font atlas`: the source and installed atlas size per language, the scale and the memory.
- `output framebuffer`: the host overlay surface (display size times content scale).
- `resolve` (SDK patch 0182, once per distinct shape, at most 48): guest region, surface pitch, samples, draw
  resolution scale, the host copy size, destination pitch, height and format. The resolves that cover the whole frame
  show whether the interface is drawn into a render target at the scaled size or at 1280x720.
- `texture` (SDK patch 0182, at most 96): size, format, filters and tiling of each distinct 2D texture the draws bind,
  so the button, tab and menu bar sizes and the filter modes are visible next to the render target sizes.

The existing `Internal render resolution:` and `Graphics config:` lines give the configured sizes.

## Why every resolve reported draw scale 1x1

Session 062 ran with `render_scale=2` and logged `Internal render resolution: 100% 2560x1440`, but every resolve, the
full 1280x720 frame included, reported `draw scale 1x1` and a host copy of the guest size. The backend reads only
`gpu.resolution_scale_x` and `_y` (`XenosGraphicsDriverBase::GetResolutionScaleX`, once when the command processor
starts). Up to ReXGlue v0.11 the launcher's `resolution_scale` was that SDK setting itself; since the v0.12 migration
Crackdown keeps it as `crackdown.resolution_scale`, and nothing copied it to the two SDK settings. The game, its menus
included, has been rasterized at 1x and stretched by presentation, and the internal resolution line described the
setting, not the renderer.

`ApplyResolutionScale` (`src/settings.cpp`, the same mapping as Iron Man 2's) now sets both axes from the setting at
both start paths (`ApplyDerivedSettings` and once the runtime's settings exist). With it, EDRAM, render targets and
resolves are scaled by the SDK's own draw resolution scaling, so XUI figures and text rasterize at 2560x1440 for
`render_scale=2` while scene coordinates stay 1280x720. The scale applies to every render target at once: the SDK has one
draw resolution scale per command processor, so the interface cannot be drawn at output resolution independently of
gameplay.

The concepts in the log are separate: the configured `resolution_scale` and `internal_render_scale`, the SDK draw
resolution scale (now the configured one, reduced only when the device cannot support it, which the SDK logs), the
host render target size (draw scale times internal render percent), the 1280x720 guest canvas the XUI scenes use, the
output framebuffer (`NATIVE_UI_HD output framebuffer`, the window or fullscreen surface, which changes with the window
mode), the window size, and the display content scale (1.25 in session 062).

## Not changed

The PNG textures keep their size. Only 3 of the scene elements that show them are `XuiImage` elements; the rest are
figure and visual fills, and whether those fills map the texture by its size in texels was not established, so a
larger replacement could change what is drawn. No replacement assets were generated or installed.