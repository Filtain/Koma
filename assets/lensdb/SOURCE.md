# Lensfun Optical Calibration Database (`assets/lensdb/`)

- **Upstream project**: [Lensfun](https://lensfun.github.io/) (<https://github.com/lensfun/lensfun>)
- **Upstream commit**: `87f8212fb2378b23f40b02cb9c826894970ebb3a` (2026-12-27)
- **Source archive**: <https://codeload.github.com/lensfun/lensfun/zip/87f8212fb2378b23f40b02cb9c826894970ebb3a>
- **Archive SHA-256**: `49bd47c477833cad4b46fa04175a95109b75b939d808eb735c8433ebf9d7369a`
- **Included files**: Unmodified `data/db/*.xml` (56 XML files, DB format version 2, covering 1,062 cameras and 1,585 lenses)
- **License**: **Creative Commons Attribution-ShareAlike 3.0 Unported (CC BY-SA 3.0)** — see [`LICENSE.CC-BY-SA-3.0.txt`](LICENSE.CC-BY-SA-3.0.txt)

## Separation & Compliance Note

Koma does **not** link against `liblensfun` (LGPL-3.0). Koma implements its own
clean-room optical geometry engine (`core/optics/`) and reads these
unmodified CC BY-SA 3.0 XML calibration files at runtime as an independent data
collection. Any future modifications or additions made directly to these XML
files must remain licensed under CC BY-SA 3.0 with attribution to the Lensfun
project and its contributors.
