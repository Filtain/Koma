# NOTICE & Third-Party Licenses

Koma — Physical Film Darkroom & AI-Steered Color Grading for macOS

Copyright 2026 Koma Contributors

## 1. Koma Community License 1.0 and earlier grants

Starting with Koma 1.3.2 builds carrying this [license](LICENSE), the Koma
Community License 1.0 covers the project's original code, binaries, documentation
and independent creative data where the rights holders grant those terms.
Individuals and organizations may use official releases for paid image work.
Personal modifications are for noncommercial self-use. See the license for
contributions, distribution and commercial licensing.

**Earlier grants remain in effect.** The [Apache License 2.0](LICENSE-APACHE-2.0.txt)
continues to apply to code previously distributed under it, including the
[pre-transition source tree](https://github.com/Filtain/Koma/tree/c22d5acc9c5c70c86b293a29e09f9bd921e658bd)
where so licensed. The community license covers the new original changes to
those files, subject to any separate notices. A version number alone does
not change the license of a previously distributed copy.

## 2. Film profiles and spectral data

The recipe directory may contain material under different licenses. Apply the
following by provenance, including when one file contains several sources.
See the [recipe change log](assets/recipes/v1/CHANGELOG.txt) (in packages,
`recipes/v1/CHANGELOG.txt`).

### Koma Spectra 0.4 (when included from 1.3.2 onwards)

The community license covers Koma's independently authored fitting models,
creative calibrations and original LUT content in the five `ks04_` profiles
and matching `spectral_luts/ks04_*.lut3d` files for Gold 200, Portra 400,
Ektar 100 and PRO 400H (M1 and M2). It also covers the independently authored
scanner and print model elements of `ks04_papers_and_cmfs.json`.

These models use manufacturer datasheets, including Kodak and Fujifilm
publications. Profile metadata records the source document and page.
The prefix identifies the calibration, not exclusive ownership of every
field. Pre-existing settings, standard data, manufacturer materials and
third-party elements retain their respective rights and licenses. Any
spektrafilm adaptations remain under CC BY-SA 4.0, including within mixed files.

### spektrafilm and derivatives (CC BY-SA 4.0)

Portions of the film sensitometry curves, paper profiles, and baked spectral
LUT derivatives under [`assets/recipes/v1/`](assets/recipes/v1/) are derived from:

- **spektrafilm** by **Andrea Volpato**
- Canonical source: <https://github.com/andreavolpato/spektrafilm>
- License: **Creative Commons Attribution-ShareAlike 4.0 International (CC BY-SA 4.0)**
  (see unmodified [`SPEKTRAFILM_LICENSE.txt`](SPEKTRAFILM_LICENSE.txt))
- Modifications made by Koma Contributors are documented in
  [`assets/recipes/v1/CHANGELOG.txt`](assets/recipes/v1/CHANGELOG.txt).

Profiles and LUTs derived from spektrafilm, including legacy replay data, remain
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
