# Koma Core — Platform-Agnostic C++17 Layer

`core/` holds pure C++17 libraries with **zero dependency on Apple (`Foundation`, `Cocoa`, `UIKit`, `CoreImage`), Win32, or Android SDKs**. Every target under `core/` builds cleanly with MSVC, Clang, and GCC across **macOS, Windows, iOS, Android, and Linux**.

## Current Modules (Phase 1)

| Path | Target | Dependencies | Role |
| :--- | :--- | :--- | :--- |
| `core/color/` | `koma_core_color` | C++17 stdlib (optional `lcms2`) | Exact D65/D50 colorimetry (sRGB, Display P3, Adobe RGB, ProPhoto, Rec.2020), OkLab/OkLCH constant-L/h gamut mapping, CICP tags, ICC v2/v4 Matrix-TRC parser, and 33³ tetrahedral Display LUT baker. |
| `core/raw/` | `koma-raw` / `libraw-koma` | LibRaw (LGPL-2.1, isolated) | Out-of-process RAW decoder writing `RAW5` wide-gamut `float32` linear frames without clipping negative Display P3 / Rec.2020 coordinates. |

## Phase 2 Migration Roadmap (Foundation-Free Extraction)

The following business-logic modules currently reside in `apps/macos/src/` (and `engine/recipes/`) because they still use Objective-C `Foundation` (`NSDictionary`/`NSArray`/`NSJSONSerialization`) for convenience. In Phase 2, once swapped to `nlohmann::json` (or `yyjson`) + `std::filesystem` + `sqlite3` / `pugixml`, they move directly into `core/`:

| Target Destination | Current File | Remaining Apple Coupling to Strip |
| :--- | :--- | :--- |
| `core/optics/` | `apps/macos/src/KomaLensDB.hpp` | Pure C++ already; only replace `NSString` wrapper helper |
| `core/photo/` | `apps/macos/src/KomaPhoto.hpp`, `KomaMasks.hpp`, `KomaRaster.hpp` | Replace `NSDictionary` parsing with JSON DOM |
| `core/grading/` | `apps/macos/src/KomaAutoGrade.hpp`, `KomaReferenceMatch.hpp`, `KomaLutExport.hpp` | Replace `NSDictionary`/`NSData` image-decode shim with `core/` pixel buffer structs |
| `core/recipes/` | `engine/recipes/cf_recipe.{hpp,mm}` | Replace `NSJSONSerialization` with pure C++ JSON parser + `zlib` |
| `core/catalog/` | `apps/macos/src/CFLibraryStore.{hpp,mm}`, `KomaExternalCatalog.hpp`, `KomaXmpSidecar.hpp` | Replace `NSString`/`NSXMLDocument` with `std::string`/`sqlite3`/`pugixml` |
| `core/agent/` | `apps/macos/src/KomaAgentProtocol.hpp`, `KomaAgent.hpp` | Replace `NSJSONSerialization` with pure C++ JSON-RPC codec |
