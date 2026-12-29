# Developing Koma's renderer

## Build only what changed

On macOS 14 or later install the Xcode Command Line Tools, CMake and Python 3.10+
with the packages in [requirements.txt](../requirements.txt). Run commands from
the repository root with your virtual environment active.

```sh
bash scripts/fetch_assets.sh
make -j4 macos-dev
make -j4 -C apps/macos check-headers
python3 -B tests/macos/check_incremental.py
```

`macos-dev` checks generated sources and builds the engine, RAW helper and
application executable. Objects and Clang dependency files live in
`engine/build/obj`, `build/raw-helper/obj` and `apps/macos/build/obj`.
[The shared Make rules](../mk/compile.mk) track transitive includes, compiler
settings and the selected SDK. They check subsecond file times to catch rapid
edits and relinks on Apple's Make 3.81. A no-change run should compile and link
nothing. The incremental test checks the actual compiler and linker invocations
after `make -W`, flag changes and a library update. It uses a temporary project
for same-second header and object changes and missing dependency files.
Repository source timestamps stay unchanged.

To test the packaged UI or shaders, build a **new** bundle. The script reuses the
compiled objects, stages the assets, verifies the film catalog and signs the copy
locally. It refuses an existing destination. Without the offline Metal compiler,
the bundle loads its packaged Metal source at runtime.

```sh
make macos-app APP_OUT=build/Koma-dev.app
bash tests/macos/Check-Koma.command build/Koma-dev.app
python3 -B tests/macos/color_management.py build/Koma-dev.app
python3 -B tests/macos/catalog_replay.py build/Koma-dev.app
```

## Where changes belong

| Change | Edit here | Consumers |
|---|---|---|
| Render version, color space and proof IDs, transfer functions, matrices and white points | [color_spec.json](../core/color/color_spec.json) and [color generator](../scripts/gen_color_constants.py) | C++ reference, C ABI, Metal, generated OpenCL, WGSL, Apple canvas shaders and desktop render version |
| Film identity, display metadata, calibration variants, matching signatures and film edges | [manifest.json](../assets/recipes/v1/manifest.json) | C++ catalog, agent and desktop UI |
| Per-profile scanner, grain, halation or print tuning | `render_tuning` in the corresponding [profile](../assets/recipes/v1/) | [Portable recipe types](../core/recipes/koma_recipe.hpp), generated fallback and shared Metal/OpenCL loader |
| Metering, grade optimization, reference matching and RAW corrections | [color](../core/color/), [grading](../core/grading/) and [raw](../core/raw/) | Native hosts via C++17 pixel buffers and renderer callbacks |
| OS image buffers, display policy, native UI and file access | [platform](../platform/) and [apps](../apps/) | The corresponding OS host |

After a source change run `make gen` and review the generated diffs with the
input changes. Commit both. `make verify-generated` checks without writing and
runs before the root development build and tests. Generated sections are inline
where the runtime compiles a self-contained shader. Keep enum numbers stable for
existing hosts and update the [recipe changelog](../assets/recipes/v1/CHANGELOG.txt)
for asset changes.

## Version and display contracts

Saved edits keep their render version. Versions 1 through 8 retain their
historical film paths. Explicitly upgrading an edit or choosing a film uses the
current renderer. Check `koma_describe.renderVersion` for the running build and
`koma_editor_state.renderVersion` for the current photo.

Version 9 computes scene luminance before clipping negative RGB channels, applies
white balance in the adapted color space, and uses OkLCH hue to protect skin
tones during vibrance adjustments. The scanner and paper stages retain the
Rec.2020 working gamut until target conversion. Histograms use the output
primaries and encode linear P3 for display bins. The working texture can carry
Rec.2020 primaries with an sRGB transfer function. Pass that information
explicitly when calling an output transform.

* Use [koma_gpu_params.hpp](../core/color/koma_gpu_params.hpp) for buffer layouts.
  Metal uses 32 bytes. WGSL binding 0 requires 80 bytes including its original
  64-byte prefix. Call `WebGpuOutputParams::set_transform` and handle failure.
  The appended flags are `working_uses_srgb_oetf` and `preserve_extended_p3`.
* Proof IDs 0 through 5 cover off, sRGB, Display P3, Adobe RGB, ProPhoto RGB
  and Rec.2020. ID 6 requires a custom matrix/TRC profile on the CPU. A monitor
  ICC LUT is a separate display correction. Skip it when the OS manages
  [linear scRGB](https://learn.microsoft.com/en-us/windows/win32/api/dxgicommon/ne-dxgicommon-dxgi_color_space_type).
  Windows device profiles use [CPT_ICC with CPST_NONE](https://learn.microsoft.com/en-us/windows/win32/api/icm/ne-icm-colorprofilesubtype).
* For unbounded linear P3 analysis use the v9 Metal output transform or set
  `clampExtendedLinearP3=false` in the portable options. Signed components and
  highlights above 1 can survive this stage. `cf_engine_render_canvas` supplies
  a gamut-fitted paper-white base for the display's own highlight expansion.
  This contract does not define a PQ or HLG export or guarantee scene highlights
  that earlier film processing has already compressed.

## Verify on each backend

```sh
make core-test
make js-check
# Optional system libraries for the ICC fallback and standalone RAW5 decoder
cmake -S . -B build/portable -DKOMA_USE_LCMS2=ON -DKOMA_BUILD_RAW_HELPER=ON -DKOMA_USE_NATIVE_RESIZE=OFF
cmake --build build/portable --parallel
ctest --test-dir build/portable --output-on-failure
# Requires numpy, wgpu==0.33.0 and an available WebGPU adapter
python3 -B tests/core/gpu_parity.py build/cmake-core/output_reference --wgsl
# Requires macOS with Metal
make macos-color-test
```

The optional decoder requires [LibRaw 0.21 or newer](https://github.com/LibRaw/LibRaw/blob/0.21.0/src/postprocessing/postprocessing_utils_dcrdefs.cpp)
for Rec.2020 output. Match its headers to the installed runtime.
The macOS package uses its pinned LibRaw build. The portable scaler runs when
native resizing is disabled or unavailable. On multi-configuration CMake
generators choose a build configuration and use its binary directory for the
probe.

The [GPU probe](../tests/core/gpu_parity.py) executes the shader and compares it
with the CPU reference. It checks channel errors and CIEDE2000 on colorimetric
cases. [Film charts](../tests/core/film_chart.py) check 40 synthetic patches,
seven profiles and two output modes for each of v8 and v9. Each patch mean
must stay below 0.05 ΔE00 from its baseline. Keep the v8 baseline frozen.
For an intentional new render version, review the differences before recording
a new baseline with `--record` and a fresh path.

Metal and OpenCL execute the full film pipeline. The [OpenCL generator](../scripts/gen_opencl.py)
lowers the shared film shader during the CMake build. Edit the Metal source
and the generator, keeping formulas in one place. The generated `koma.cl`
is a build product. WebGPU tests exercise the output transform.

For a GPU with OpenCL 1.2 image support, use a [Windows QA build](../apps/windows/README.md)
or configure a host with OpenCL development libraries. The examples assume
a single-configuration build and a Python environment with NumPy.

```bash
cmake -S . -B build/cl -DKOMA_BUILD_TESTS=ON -DKOMA_BUILD_OPENCL=ON
cmake --build build/cl --target film_probe_cl --parallel 4
build/cl/engine/backends/opencl/film_probe_cl build/cl/koma.cl assets/recipes/v1 --check-grade
build/cl/engine/backends/opencl/film_probe_cl build/cl/koma.cl assets/recipes/v1 --check-tiles
python3 -B tests/core/film_chart.py build/cl/engine/backends/opencl/film_probe_cl --shader build/cl/koma.cl --version 8
python3 -B tests/core/film_chart.py build/cl/engine/backends/opencl/film_probe_cl --shader build/cl/koma.cl --version 9
```

Use `KOMA_GPU` to select a device by a case-sensitive substring of its name.
On Windows, append `.exe` and include the configuration folder when using a
multi-configuration generator. The chart checks and desktop integration
tests and compile checks cannot establish physical display accuracy. Use the
[device checklist](ColorGamut-4Platform.md#3-physical-device-acceptance-checklist-4-platforms)
for that.

## macOS ownership

[ChromaFilmApp.mm](../apps/macos/src/ChromaFilmApp.mm) handles application and
window lifecycle. Its [private interface](../apps/macos/src/KomaAppPrivate.hpp)
connects independently compiled Objective-C++ categories. Keep implementation
code in source files and test each header in isolation.

| Owner | Responsibilities |
|---|---|
| `KomaRenderController` | Preview decode, GPU work, cache entries, requests and display textures |
| `KomaExportCoordinator` | Serial export jobs and a separate, lazily created engine |
| `KomaCatalogCoordinator` | Library access, pending writes and catalog state |
| `KomaWebBridgeRouter` | WebKit messages, scheme requests and callbacks into JavaScript |
| `KomaAgentHost` | Editor IPC and local agent service lifetime |

Web commands are grouped by library, analysis, render, variants and output.
Keep WebKit types inside the macOS host. Other desktop hosts can reuse the
[transport contract](Architecture-MultiPlatform.md#desktop-webview-transport-contract-uistudio-webbridge_transportjs)
and shared UI without compiling Objective-C++.
