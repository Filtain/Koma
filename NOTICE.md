# NOTICE & Third-Party Licenses

Koma — Native macOS Physical Film Darkroom & AI-Steered Color Grading

Copyright 2026 Koma Contributors

## 1. Koma Source Code (Apache License 2.0)

Unless explicitly noted below, all original source code in this repository —
including the pure C++ core (`core/`), optical darkroom engine (`engine/`),
cross-platform color management modules (`platform/`), shared desktop studio UI
(`ui/`), platform application shells (`apps/`), MCP / CLI / Python agent SDK &
skills (`sdk/`), build scripts (`scripts/`), and tests (`tests/`) —
is licensed under the **Apache License, Version 2.0** (see [`LICENSE`](LICENSE)).

Photographs and rendered images exported by users with Koma belong solely to
the user with no copyleft or royalty obligations.

---

## 2. Film Profiles, Sensitometry & Spectral LUT Derivatives (CC BY-SA 4.0)

Portions of the film sensitometry curves, paper profiles, and baked spectral
LUT derivatives under [`assets/recipes/v1/`](assets/recipes/v1/) are derived from:

- **spektrafilm** by **Andrea Volpato**
- Canonical source: <https://github.com/andreavolpato/spektrafilm>
- License: **Creative Commons Attribution-ShareAlike 4.0 International (CC BY-SA 4.0)**
  (see unmodified [`SPEKTRAFILM_LICENSE.txt`](SPEKTRAFILM_LICENSE.txt))
- Modifications made by Koma Contributors are documented in
  [`assets/recipes/v1/CHANGELOG.txt`](assets/recipes/v1/CHANGELOG.txt).

Per CC BY-SA 4.0, all derived profiles and LUTs under `assets/recipes/v1/` remain
licensed under **CC BY-SA 4.0** and must retain attribution to Andrea Volpato
and the canonical source above. The name "spektrafilm" is not part of Koma's
branding and is referenced purely for factual attribution.

---

## 3. LibRaw (LGPL-2.1)

Koma uses an unmodified snapshot of **LibRaw** (`42f89c165763272a5482a254c446337f8048e0df`)
under the **GNU Lesser General Public License version 2.1 (LGPL-2.1)** option:

- Copyright (C) 2008-2026 LibRaw LLC (<http://www.libraw.org>)
- Upstream snapshot: <https://codeload.github.com/LibRaw/LibRaw/zip/42f89c165763272a5482a254c446337f8048e0df>
- License & copyright files: [`vendor/LICENSE.LGPL`](vendor/LICENSE.LGPL),
  [`vendor/COPYRIGHT`](vendor/COPYRIGHT), [`vendor/SOURCE.md`](vendor/SOURCE.md)
- Isolation & rebuildability: LibRaw is compiled as a standalone dynamic library
  (`Contents/Frameworks/libraw-koma.dylib`) invoked only by the separate helper
  subprocess (`Contents/Helpers/koma-raw`). Anyone can rebuild or replace
  `libraw-koma.dylib` via `bash core/raw/build.sh`.

---

## 4. SkySegmentation CoreML Model (MIT License)

Local AI sky segmentation uses converted U²-Net CoreML weights:

- Original project: [xiongzhu666/Sky-Segmentation-and-Post-processing](https://github.com/xiongzhu666/Sky-Segmentation-and-Post-processing)
  (Copyright 2021 xiongzhu666, **MIT License**)
- FP16 CoreML conversion: [melmass/skyseg-coreml](https://huggingface.co/melmass/skyseg-coreml/tree/0072739591cf0074bfb5d57a32810e7085b15f4c)
  (converted from [JianyuanWang/skyseg](https://huggingface.co/JianyuanWang/skyseg))
- License & provenance: [`vendor/skyseg/LICENSE`](vendor/skyseg/LICENSE),
  [`vendor/skyseg/SOURCE.md`](vendor/skyseg/SOURCE.md)

---

## 5. Spectral Calibration Reference Datasets

The spectral tables and film/paper colorimetric profiles bundled under `assets/recipes/v1/`
were validated against the following publicly published colorimetric datasets:

- **CIE Standard Illuminants D55, D65, D75 & CIE 1931 2° Color Matching Functions**
  — International Commission on Illumination (CIE)
- **NIST Human Skin Reflectance Dataset** (`JResNIST_skinrefl v3`)
  — National Institute of Standards and Technology (NIST)
- **BabelColor ColorChecker Average 30 Spectral Data** (`CC_Avg30_spectrum_CGATS`)
  — BabelColor
