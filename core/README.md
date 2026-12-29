# Koma Core — Platform-Agnostic C++17 Layer

The libraries here expose portable C++17 interfaces. They keep platform SDKs
out of the color, grading, lens correction and RAW processing algorithms.
Native image scalers are selected at build time. Run `make core-test` from the
root, or see [Developing Koma's renderer](../docs/Rendering-and-Builds.md)
for the GPU probes and optional dependencies.

## Current modules

| Directory | CMake target | Responsibilities |
|---|---|---|
| [catalog](catalog/) | `koma_core_catalog` | SQLite upgrades, journaling, snapshots, albums, relinking, metadata, virtual copies, XMP and read-only external catalog import |
| [edit](edit/) | `koma_core_edit` | Versioned film controls, grade and mask buffers, layout, LUT baking, selection refinement and image sampling |
| [tasks](tasks/) | `koma_core_tasks` | Cancellation generations, render tickets and serial background jobs |
| [studio](studio/) | `koma_studio` | Portable JSON document adapter, compressed selection rasters, canvas composition, reference trials and burst analysis |
| [color](color/) | `koma_core_color` | Color space conversion, output transforms, metering, histograms and ICC LUTs with optional LittleCMS2 |
| [recipes](recipes/) | `koma_core_recipes` | Header-only catalog generated from the film manifest and profile tuning |
| [grading](grading/) | `koma_core_grading` | Image statistics, film ranking, reference matching and automatic grading with a renderer callback |
| [optics](optics/) | `koma_core_optics` | Lens calibration lookup and corrections |
| [raw](raw/) | `koma_core_raw` | White balance, highlight recovery and portable area scaling. macOS can select the Accelerate adapter. |
| [raw/main.cpp](raw/main.cpp) | `koma-raw` | Optional LibRaw helper writing oriented RAW5 float32 frames in extended linear sRGB |

## Host boundaries

The shared [catalog store](catalog/koma_catalog_store.hpp) owns its SQLite
connection, transactions and recovery journal. A host serializes commands and
reports commit status to the shared editor. The [desktop file adapter](../platform/desktop/koma_catalog_files.cpp)
implements OS file locks, flush and atomic publication. See the
[recovery guide](../docs/Catalog-Recovery.md) for the backup and restore workflow.

Metal and OpenCL read the same [spectral profiles and compressed LUTs](../engine/recipes/)
through C++ and zlib. Keep native dictionary conversion in the host. The
Windows shell uses `koma_studio` and the macOS shell maps Foundation objects
into the same `koma::edit` structures. macOS uses its own queues and the
shared render tickets. Image decoders, OS dialogs, display surfaces, the
model runtime and local Agent transport stay behind native adapters.
