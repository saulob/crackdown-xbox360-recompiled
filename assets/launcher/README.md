# Launcher header art and icons

`header-art.png` is the active runtime header artwork (2272x464, 32-bit RGBA PNG, aspect ratio 4.8966:1).
It depicts the futuristic Pacific City skyline with blue and cyan illumination and a dark left-side gradient
that keeps the launcher title, version, and author text legible at all supported window sizes and DPI scales.

## Preparation workflow

`header-art.png` is prepared directly from the custom source artwork (`Gemini_Generated_Image_fnalatfnalatfnal.png`)
at its native 2272x464 resolution without stretching or cropping, converted to 32-bit RGBA PNG with lossless
compression and smoothstep alpha feathering along the already-dark left edge (0%..16%) and bottom edge (90%..100%)
so it blends seamlessly into the header background gradient and panel gap:

```powershell
$src = (Resolve-Path 'Gemini_Generated_Image_fnalatfnalatfnal.png').Path
$dst = Join-Path (Resolve-Path 'assets\launcher').Path 'header-art.png'
$vf = "format=rgba,geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='255*(min(X/(0.16*W),1)*min(X/(0.16*W),1)*(3-2*min(X/(0.16*W),1)))*(min((H-1-Y)/(0.10*H),1)*min((H-1-Y)/(0.10*H),1)*(3-2*min((H-1-Y)/(0.10*H),1)))'"
ffmpeg -y -i $src -vf $vf -compression_level 9 -pred none -frames:v 1 $dst
```

At runtime, the launcher loads `assets/launcher/header-art.png` relative to the executable folder, anchors it
to the right edge of the header using an aspect-preserving crop (`src/launcher_header_art.h`), and clips it
strictly to the header region.

`header-art.svg` is retained in git history as the legacy minimalist artwork and is not used by CMake, builds,
or packaging scripts to regenerate `header-art.png`.

## Other launcher assets

- `sponsor-heart.png`: 64x64 RGBA PNG used by the footer Sponsor button and About page Sponsor card.
- `icons/*.svg`: monochrome sidebar page icons embedded at build time via `src/embed_files.cmake` and
  rasterized at exact physical pixel sizes with NanoSVG (`src/page_icons.cpp`).
