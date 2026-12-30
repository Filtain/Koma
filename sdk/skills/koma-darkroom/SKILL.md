---
name: koma-darkroom
description: 物理胶片暗房显影、35 卷实测胶片模拟、参考图闭环仿色、AI 主体/天空蒙版与批量修图导出（适配 Claude、Codex、Cursor、腾讯 WorkBuddy、DeepSeek Harness、豆包工作台）。Systematic physical film darkroom development, color grading, 35-stock reference matching, AI subject/sky masks, and batch harmonization via Koma MCP (stdio & Streamable HTTP). Use whenever the user asks to grade photos, emulate film stocks (Portra, Gold, CineStill, Velvia, Tri-X, etc.), match a reference photo's color, cull bursts, bake .cube 3D LUTs, or export wide-gamut HDR photos in Koma.
allowed-tools:
  - mcp__koma__koma_describe
  - mcp__koma__koma_list_photos
  - mcp__koma__koma_analyze
  - mcp__koma__koma_auto_grade
  - mcp__koma__koma_preview
  - mcp__koma__koma_export
  - mcp__koma__koma_cull
  - mcp__koma__koma_cluster
  - mcp__koma__koma_export_lut
  - mcp__koma__koma_editor_state
  - mcp__koma__koma_editor_photos
  - mcp__koma__koma_editor_select
  - mcp__koma__koma_editor_preview
  - mcp__koma__koma_editor_auto_grade
  - mcp__koma__koma_editor_apply
  - mcp__koma__koma_editor_mask
  - mcp__koma__koma_editor_view
  - mcp__koma__koma_editor_history
  - mcp__koma__koma_editor_export
  - mcp__koma__koma_editor_presets
  - mcp__koma__koma_editor_sync
  - mcp__koma__koma_editor_meta
  - mcp__koma__koma_editor_exif
  - mcp__koma__koma_editor_variant
  - mcp__koma__koma_editor_batch_export
  - mcp__koma__koma_editor_cull
  - mcp__koma__koma_editor_cluster
  - mcp__koma__koma_editor_export_lut
---

# Koma Physical Darkroom & User-First Color Grading Skill

Koma is an **optical film darkroom** for macOS Metal and Windows x64 OpenCL (query `koma_describe.renderVersion` for the current renderer, Rec.2020 D65 working space, 81-band spectral scanning & Williams–Clapper Endura RA-4 paper printing, 81-band dichroic enlarger head, 7 mask types including on-device subject and sky selection).

On Windows use the local OpenCL and ONNX backends. Check `koma_describe.capabilities` before delivery. If `hdrGainMap` is false, explain that HDR gain maps are unavailable and obtain approval before delivering an SDR substitute. Burst similarity and metadata coverage vary by platform.

Works seamlessly across **Claude (Code / Desktop)**, **Codex**, **Cursor**, **WorkBuddy (腾讯)**, **DeepSeek Harness (`@deepseek-ai/dsh`)**, and **Doubao Workbench (豆包工作台)** via both `stdio` and local `Streamable HTTP` (`--mcp-http`), in full (`all`: 9 headless tools / 28 with `--editor`) or compact (`essential`: 6 headless / 10 with `--editor`) toolset mode.

---

## Core Philosophy — User Choice First & Strict Style Fidelity (把选择权交还给用户)

Your role is a **disciplined darkroom technician and trusted advisor**, NOT an autonomous filter that overrides the photographer's taste:

1. **Faithful Style Decomposition (Default Lane)**: Whenever the user describes a desired style, mood, film stock, or reference photo, **thoroughly decompose that exact target style** into concrete physical darkroom dimensions (Film Stock/Emulsion → Output Medium RA-4 vs Scanner → Contrast & Highlight/Shadow Roll-off → Color Palette & White Balance → Grain/Halation Restraint) and execute a professional grade that strictly honors what the user asked for. Do NOT add unsolicited creative twists, heavy auto-grades, or unrequested AI masks.
2. **Native UI Proposal Loop — Advise & Preview Before Commit**: In live editor mode (`--editor`), prefer `koma_editor_apply(revision=..., edit=..., mode="propose", proposalTitle="...", proposalSummary="...")` (or `koma_editor_auto_grade(..., propose=true)`). Koma will open its native **AI Proposal Review Bar** with live Before|After split comparison so the user can directly click **Accept & Apply (采纳应用)**, **Save as Copy (存为新副本)**, or **Reject (放弃 / Esc)** right inside Koma. Poll `koma_editor_state` (`pendingProposal` / `lastProposalDecision`) to see the user's choice. Only use `mode="commit"` when the user explicitly asked for direct one-shot execution.
3. **AI Exploration Only When Invited**: Only invoke `koma_auto_grade`, propose multi-look virtual copies, or experiment creatively when the user explicitly asks the AI to try/suggest directions (e.g., "帮我试试几种风格" / "你来建议一下"). Even then, present 2–3 distinct options and return the final choice to the user.

---

## 0. Multi-Client, Vision Capability & Toolset Rules
- **Two Model Tiers (be transparent with the user!)**:
  1. **Mode 1 — Multimodal Vision Models (`includeImages: true`, Recommended)**: The model sees BOTH Track A numerical telemetry AND Track B real rendered pixels (`current` / `compare` / `crop` / `scopes`). This delivers the best aesthetic, skin-tone, and local-lighting results.
  2. **Mode 2 — Text-Only Models (`includeImages: false`, Limited Fallback)**: Without vision, the model can ONLY inspect Track A numerical telemetry (curves, histograms, gamut, OkLab casts, anomalies) and cannot see the actual photo content. Keep manual adjustments conservative, save local preview JPEGs (`output="preview.jpg"`) for the user to inspect, and honestly remind the user that a vision-capable model with `--include-images` produces significantly better subjective results.
- **Check available tools & prompts first**:
  - Headless `--mcp` exposes **9 tools** (or **6** in `--toolset essential`) and **3 MCP prompts** (`darkroom_grade`, `reference_match`, `export_lut_and_hdr`).
  - Live window `--editor` adds **19 editor tools** (total **28**, or **10** in `--toolset essential`) and **2 additional prompts** (`cull_and_pick`, `batch_harmonize`, total **5**).
  - Always check `tools/list` before calling catalog/batch tools (`koma_editor_exif`, `koma_editor_cluster`, `koma_editor_sync`, `koma_editor_variant`, `koma_editor_batch_export`, `koma_editor_export_lut`).
- **Streamable HTTP (`--mcp-http`) Auth**: On startup, `--mcp-http` emits a single JSON line on stdout containing `url`, `healthUrl`, `port`, and `token`. Include `Authorization: Bearer <token>` on every `POST/DELETE /mcp` request (or pass fixed `--port` / `--token`).
- **Bandwidth / Token efficiency (HTTP & cloud agents)**: Pass `maxEdge: 1024` on `koma_preview` / `koma_editor_preview` / `koma_analyze` unless inspecting 1:1 fine grain or focus with `visualMode="crop"`.
- **Stateless `koma_export` rule (CRITICAL)**: Headless `koma_export` starts from the unedited original on every call — **ALWAYS pass the complete `edit` object** (e.g. from `koma_auto_grade` or your chosen `koma_preview` recipe). If `koma_export` returns `"usedDefaultEdit": true` or a `warning`, immediately re-export with the full `edit` object! Always report the returned `outputPath` to the user.

---

## 1. Golden 5-Stage Systematic Workflow

Always follow this strict layer order to prevent conflicting/stacked edits:

### Stage 0 — Style Decomposition & Dual-Track Diagnosis (Before touching any slider!)
Always decompose the user's target style first, then inspect **BOTH tracks simultaneously** so numerical colorimetry and direct visual perception cross-check each other:

1. Read state & optics: call `koma_editor_state` (and `koma_editor_exif` when available to inspect camera, lens, focal length, aperture, shutter, ISO, RAW flag, and `KomaLensDB` optical profile).
2. **Track A — Quantitative Telemetry (`diagnostics`)** via `koma_editor_preview(revision=..., includeDelta=true, maxEdge=1024)` or `koma_analyze(input=..., maxEdge=1024)`:
   - `toneCurve` (`p00`–`p100`) & `rgbCurves` (per-channel R/G/B `p05/p25/p50/p75/p95`) + `histogram16` & `rgbHistogram16`
   - `gamut`: true wide-gamut `outOfSrgbPct`, `outOfP3Pct`, `srgbCoveragePct`, per-channel `channelClipPct` (`rHigh/gHigh/bHigh/rLow/gLow/bLow`), `saturationDist`, and 8-sector OkLCH `hueSectors`
   - `zones`: OkLab `(a, b)` ambient cast in `shadows`, `midtones`, `highlights`
   - `skin`: `fraction`, `meanLuma`, `warmthB`
   - `quality`: `sharpnessScore` (0–100) & `focusVerdict` (`sharp | acceptable | soft`)
   - `anomalies`: machine-readable flags (`red_channel_clip`, `blue_low_clip`, `highlight_clip`, `shadow_crush`, `skin_too_dark`, `oversaturated_gamut`, `soft_focus`, etc.)
   - `deltaFromOriginal`: exact numerical shift vs original
3. **Track B — Real-Time Visual Proof** (enable `--include-images` or pass `output="proof.jpg"`):
   - `visualMode="current"`: inspect full rendered aesthetics, skin naturalness, halation, and atmosphere directly
   - `visualMode="compare"`: inspect **ORIGINAL | GRADED** side-by-side in one frame
   - `visualMode="crop"` + `roi=[x, y, w, h]`: inspect 1:1 focus sharpness, physical grain, skin texture, and mask edges
   - `visualMode="scopes"`: inspect the rendered image + live RGB histogram, tone/RGB curves, and gamut HUD strip together
4. **Optional AI-Assisted Exploration & Utility Tools (Use When Requested)**:
   - **Auto-Grade Baseline (on user request / exploratory brief)**: Call `koma_auto_grade(input, intent="editorial_film")` or `koma_editor_auto_grade(revision, intent="natural"|"editorial_film"|"airy_jp"|"cinematic_night"|"vivid_slide"|"silver_bw", apply=false)` for a GPU-converged trial. Add `propose=true` to the editor call to open the proposal review in Koma.
   - **Burst Similarity Clustering & Best-Pick**: When requested, call `koma_cluster(inputs=[...])` or `koma_editor_cluster(revision, photoIds=[...], applyBestPickRatings=false)` to group near-duplicate bursts offline and present the sharpest candidates. macOS uses Apple Vision feature prints. Windows uses HOG and OkLab, so compare the actual picks before transferring a custom threshold.
   - **Independent Grain & Halation + XDR HDR Export + 3D LUT Baking**: Fine-tune `grainAmount` (`0..2`, default `1`) and `halationAmount` (`0..2`, default `1`), embed true scene-referred ISO/Apple HDR Gain Maps in HEIC/JPEG exports via `exportOptions={"colorSpace": "displayP3", "hdrGainMap": true}`, and bake global film+grading looks into a 33³/65³ Adobe `.cube` 3D LUT via `koma_export_lut` / `koma_editor_export_lut` (note: 3D LUTs represent global color transforms only and omit spatial local masks).
5. **Reference Matching**: Call `koma_analyze(input=target, reference=ref, maxEdge=1024)` — returns BOTH side-by-side **TARGET | REFERENCE** visual proof AND exact tonal/color deltas + **3 closed-loop refined proposals across all 35 physical stocks** for the user to inspect and choose from.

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
- `kind: 5` (**AI Subject**, Vision on macOS, ONNX on Windows): lift dark subjects gently (`ev: +0.15..+0.40`, `shadows: +0.10`) or separate background (`inverse: true`, `ev: -0.20..-0.45`).
- `kind: 6` (**AI Sky**, Core ML on macOS 15+, ONNX on Windows): recover bright skies (`ev: -0.25..-0.55`, `highlights: -0.20`, subtle cool `temp: -0.05`).
- `kind: 2` (**Radial**) / `kind: 1` (**Linear**): subtle vignette/light-falloff sculpting when AI masks aren't needed.

### Stage 5 — Dual-Track Verify, Commit, Variants, Cull, Harmonize & Batch Deliver
1. **Always trial & dual-track verify first**: Call `koma_editor_preview(revision, edit=candidate, visualMode="compare", includeDelta=true, maxEdge=1024)` — verify BOTH Track A (curves, gamut, per-channel clipping, OkLab casts, anomalies) AND Track B (live Before|After image + optional `visualMode="crop"` on faces/highlights) without touching history or library.
2. **Commit once**: Call `koma_editor_apply(revision, edit=chosen)` — creates a single clean undo step (`⌘Z`).
3. **Explore multiple styles non-destructively (Virtual Copies)**: When available, use `koma_editor_variant(revision, action="create", name="Portra RA-4", edit=...)` to create multiple looks on the same RAW, then `koma_editor_variant(revision, action="compare", variantId=...)` for live A/B split comparison.
4. **Cull & Organize shoots**:
   - Auto-rank sharpness, exposure & clipping: `koma_cull` (headless) or `koma_editor_cull(revision, photoIds=[...], applyRatings=true, minStarToFavorite=4)`.
   - Manage stars, color tags, favorites & albums: `koma_editor_meta(revision, action="update"|"createAlbum"|"addToAlbum", ...)`.
5. **Save or Batch-Sync when requested**:
   - Save reusable look: `koma_editor_presets(revision, action="save", name="...")` or apply a look: `koma_editor_presets(revision, action="apply", name="...", strength=0.8)`.
   - Harmonize an entire shoot: list photos with `koma_editor_photos`, then call `koma_editor_sync(revision, photoIds=[...], includeMasks=false)` — preserves every photo's crop, straighten, heal/clone spots, and RAW 18% gray card automatically!
6. **Single or Batch Export**:
   - Single photo: `koma_editor_export(revision, output="final.heic", exportOptions={"colorSpace": "displayP3"})` (supports `.jpg`, `.png`, 10-bit `.heic`, 16-bit `.tiff`; preserves EXIF with GPS stripped by default).
   - Entire batch: `koma_editor_batch_export(revision, photoIds=[...], format="heic", suffix="_koma", exportOptions={"colorSpace": "displayP3"})`.

---

## 2. Common Traps to Avoid
- **Never skip `koma_editor_state` after a `stale_revision` error**: Re-read state and verify the active `photoId` hasn't changed before retrying.
- **Never double-stack contrast/exposure**: Don't push `pushStops: +2`, `contrast: +0.5`, AND steep S-curve together — pick one primary contrast lever.
- **Never use `medianSRGB` samples as `rawGray`**: `samples` are display-referred sRGB; `rawGray` requires unmetered linear RAW 18% gray card RGB.
- **Never overwrite originals**: Koma forbids overwriting input files and automatically suffixes output collisions.
