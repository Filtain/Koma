---
name: koma-darkroom
description: Systematic physical film darkroom development, color grading, reference matching, and batch harmonization via Koma MCP / CLI on macOS. Use when the user asks an AI agent to grade photos, emulate film stocks, match a reference photo's look, sculpt lighting with subject/sky masks, manage presets, or harmonize a shoot in Koma.
---

# Koma Physical Darkroom & Systematic Color Grading Skill

Koma is a macOS Metal **optical film darkroom** (render v8, Rec.2020 D65 working space, 81-band spectral scanning & Williams–Clapper Endura RA-4 paper printing, 81-band dichroic enlarger head, 7 mask types including on-device Vision Subject & Core ML Sky).

Your job is to act like a **master darkroom printer + colorist**: diagnose quantitatively first, let the physical emulsion & paper carry 70% of the look, make restrained non-destructive trials, verify scopes before committing, and never crush film character under heavy digital sliders.

---

## 1. Golden 5-Stage Systematic Workflow

Always follow this strict layer order to prevent conflicting/stacked edits:

### Stage 0 — Quantitative Diagnosis (Before touching any slider!)
1. In live editor mode, call `koma_editor_state` to inspect `photoId`, `revision`, `renderVersion`, and current `edit`.
2. Call `koma_editor_preview(revision=...)` (or `koma_analyze(input=...)` in headless mode) to obtain **quantitative scopes (`diagnostics`)**:
   - `tones`: `p02`, `p10`, `p25`, `p50` (midtone), `p75`, `p90`, `p98`, `contrast`, `dynamicRange`
   - `zones`: OkLab `(a, b)` ambient cast in `shadows`, `midtones`, `highlights` (`+a` magenta / `-a` green, `+b` warm yellow / `-b` cool blue)
   - `skin`: `fraction`, `meanLuma`, `warmthB`
   - `framing`: `centerLuma`, `outerLuma`, `darkOuterFrac`, `brightFrac`
   - `histogram16`: 16-bin normalized luminance distribution
   - `shadowClipPct` & `highlightClipPct`
3. **Reference Matching**: If the user supplies a reference image in the input folder, call `koma_analyze(input=target, reference=ref)` first. It returns exact tonal/color-cast `delta` plus **3 schema-valid starting proposals** (`balanced`, `atmosphere`, `film_pure`) that you can trial and refine.

### Stage 1 — Geometry & Cleanup (`corrections`, pre-develop)
Fix framing before judging exposure/color:
- Horizon straighten (`angle`), 90° turns (`turns`), crop & aspect ratio (`crop`, `aspect`), lens distortion/perspective (`distortion`, `horizontal`, `vertical`), lateral CA (`caRed`, `caBlue`), and dust/blemish removal (`spots` with `heal` or `clone`).

### Stage 2 — Physical Darkroom Foundation (70% of the look!)
Choose the film stock and physical output medium FIRST — never try to fake a film's native palette with extreme HSL sliders:

| Scene / Intent | Recommended `recipeId` | Medium (`outputMode`) | Key Darkroom Controls |
|---|---|---|---|
| Portraits, skin, documentary, soft highlights | `portra400_documentary` | `1` (Endura RA-4 Glossy) or `0` (Scanner) | `userExposureEv` (+0.1..+0.4 for airy skin), `userWarmth` |
| Warm golden daylight, nostalgia, amber tones | `gold200_vintage` | `1` (RA-4) or `0` (Scanner) | `userExposureEv`, `userWarmth` (+0.05..+0.20) |
| Airy Japanese greens, soft overcast, cool clean skies | `pro400h_airy` | `0` (Scanner) or `1` (RA-4) | `userExposureEv` (+0.2..+0.5) |
| Night streets, neon lights, tungsten halation | `cinestill800t_cinema` | `0` (Scanner) or `1` (RA-4) | `pushStops: 1` for gritty nights, `userWarmth` (-0.1..+0.1) |
| Vivid landscape, slide punch, deep blues & reds | `velvia50_slide` | `0` (Slide Lightbox) | `userExposureEv` (-0.2..+0.2) |
| Classic silver-gelatin B&W, documentary texture | `trix400_bw` | `0` or `3` (Baryta Matte) | `pushStops: 1..2` for high-contrast grain |

- **Output Medium rule (`outputMode`)**:
  - `0` = 81-band Minilab Scanner (cleanest latitude, slightly flatter neutral base, best when doing heavier Layer-2 grading or matching Fuji/Noritsu scans).
  - `1` = Endura RA-4 Glossy Print (richest optical color density, 81-band dichroic head, silky pre-flash highlights, velvety blacks — best default for authentic darkroom print look!).
  - `2` = Endura RA-4 Pearl (slightly softer highlight sheen); `3` = FineArt Baryta Matte (soft matte gallery aesthetic).
- **Exposure discipline**: Prefer adjusting `userExposureEv` (or `printExposureEv`) first to place midtones (`p50` around `0.42–0.54` for daylight, `0.24–0.36` for moody/night) rather than pushing `grading.exposureEv` past `±0.6`.
- **Neutralizing casts**: Use `userWarmth` (81-band dichroic head) for broad warm/cool shifts before reaching for digital `temp`/`tint`.

### Stage 3 — Restrained Global Grading (`grading`)
Make small, complementary refinements guided by `diagnostics`:
- **Highlights & Shadows**: Keep `highlightClipPct < 0.5%` and `shadowClipPct < 0.5%` (unless intentionally high-contrast B&W/silhouette).
- **Zone color balance**: Use `wheelShadows`, `wheelMidtones`, `wheelHighlights` (keep magnitude `<= 0.25` for subtle split-toning) to match reference `zones.{shadows,midtones,highlights}` `(a, b)` casts.
- **Skin protection**: When `diagnostics.skin.fraction > 0.03`, keep `diagnostics.skin.meanLuma` in `0.50–0.68` and avoid pushing orange/red HSL hue or tint hard enough to turn skin magenta or olive.
- **Optical atmosphere**: Use `mistAmount` (`0.12–0.38`) for subtle Black Pro-Mist highlight bloom; `flashAmount` (`0.25–0.55`) only for Y2K / direct-flash looks.

### Stage 4 — Local Light Sculpting (`koma_editor_mask`)
Use masks to shape depth rather than over-processing globally:
- `kind: 5` (**AI Subject**, on-device Vision): lift dark subjects gently (`ev: +0.15..+0.40`, `shadows: +0.10`) or separate background (`inverse: true`, `ev: -0.20..-0.45`).
- `kind: 6` (**AI Sky**, on-device Core ML, macOS 15+): recover bright skies (`ev: -0.25..-0.55`, `highlights: -0.20`, subtle cool `temp: -0.05`).
- `kind: 2` (**Radial**) / `kind: 1` (**Linear**): subtle vignette/light-falloff sculpting when AI masks aren't needed.

### Stage 5 — Trial, Verify, Commit, Harmonize & Export
1. **Always trial first**: Call `koma_editor_preview(revision, edit=candidate, samples=[...])` — this renders non-destructively without touching UI, history, or library.
2. Compare `diagnostics` & `samples` (and visual preview if `--include-images` is enabled). Iterate until clean.
3. **Commit once**: Call `koma_editor_apply(revision, edit=chosen)` — creates a single clean undo step (`⌘Z`).
4. **Show the user**: Call `koma_editor_view(revision, compare=true, split=0.5)` so the user immediately sees Before/After.
5. **Save or Batch-Sync when requested**:
   - Save reusable look: `koma_editor_presets(revision, action="save", name="...")` or apply a look: `koma_editor_presets(revision, action="apply", name="...", strength=0.8)`.
   - Harmonize an entire shoot: list photos with `koma_editor_photos`, then call `koma_editor_sync(revision, photoIds=[...], includeMasks=false)` — preserves every photo's crop, straighten, heal/clone spots, and RAW 18% gray card automatically!
6. **Export**: Call `koma_editor_export(revision, output="final.tiff", exportOptions={"colorSpace": "displayP3"})` (omit sizing for full resolution; use `.tiff` for 16-bit archival or `.jpg` with `jpegQuality: 95` for web).

---

## 2. Common Traps to Avoid
- **Never skip `koma_editor_state` after a `stale_revision` error**: Re-read state and verify the active `photoId` hasn't changed before retrying.
- **Never double-stack contrast/exposure**: Don't push `pushStops: +2`, `contrast: +0.5`, AND steep S-curve together — pick one primary contrast lever.
- **Never use `medianSRGB` samples as `rawGray`**: `samples` are display-referred sRGB; `rawGray` requires unmetered linear RAW 18% gray card RGB.
- **Never overwrite originals**: Koma forbids overwriting input files and automatically suffixes output collisions.
