# Contributing to Koma

Thank you for your interest in contributing to **Koma**!

## Development Environment

The portable libraries require a C++17 compiler and CMake 3.20 or newer.
For the macOS application use macOS 14 or later with the Xcode Command Line
Tools and Python 3.10+ in a virtual environment. Install the build and test
dependencies with `python3 -m pip install -r requirements.txt`. Xcode's offline
Metal compiler is optional. The app can compile its packaged shaders at runtime.

See [Developing Koma's renderer](docs/Rendering-and-Builds.md) for module
ownership, cross-platform verification and the versioned output contract.

## Building Locally

```bash
# Ensure optional external assets (SkySegmentation CoreML weights & LibRaw) are present and verified
bash scripts/fetch_assets.sh

# Reuse objects during development
make -j4 macos-dev

# Package a locally signed app at a path that does not exist yet
bash apps/macos/scripts/build.sh build/Koma.app
```

## Running the Verification Suite

Before opening a pull request, run the offline smoke test and agent test suites against your built bundle:

```bash
APP="$PWD/build/Koma.app"
bash tests/macos/Check-Koma.command "$APP"
python3 -B tests/macos/p7.py "$APP"
python3 -B tests/macos/agent.py "$APP"
uv run --no-project --with 'mcp>=1.12,<2' python -B tests/macos/agent_mcp.py "$APP"
uv run --no-project --with pillow python -B tests/macos/agent_systematic.py "$APP"
uv run --no-project --with 'mcp>=1.12,<2' --with pillow python -B tests/macos/agent_editor.py "$APP"
```

If you touch the cross-platform colorimetry or display management modules (`core/color/`, `platform/`), also run the root CMake/CTest verification suite:

```bash
make verify-generated
make core-test
# On a Metal-capable Mac
make macos-color-test
# Or invoke CMake directly:
cmake -S . -B build/cmake-core && cmake --build build/cmake-core --parallel && ctest --test-dir build/cmake-core --output-on-failure
```

## Core Engineering Invariants

1. **Non-destructive by default**: Never overwrite user source photographs or silently mutate legacy catalog edits.
2. **Versioned render parity**: Preserve saved v1–v8 edits bit-for-bit. Introduce intentional changes under a new render version in [color_spec.json](core/color/color_spec.json). Run `make gen` after changing that file, recipe metadata or tuning. Review generated changes and the corresponding chart baselines.
3. **Strict agent contract**: All new MCP/CLI tools must validate arguments against strict JSON schemas, respect revision optimistic concurrency in live editor mode, and include automated test coverage.

## Licensing of Contributions

You may fork Koma and share the branches, patches and pull requests needed
for upstream review under the [Koma Community License 1.0](LICENSE). Keep
standalone builds and unrelated changes private for personal, noncommercial
use. Contact the [maintainers](https://github.com/Filtain/Koma) before
distributing builds or undertaking commercial integration.

- Submit only work you have the right to contribute. You keep your copyright.
  By intentionally submitting original changes under the community license,
  you allow the Koma project to review, modify, merge, build and distribute
  them in the official source and releases under that license, including
  the permission for users to do paid image work. This permission does not
  transfer ownership or grant blanket permission to relicense your work.
- Identify any separately licensed material and its provenance in your pull
  request. Preserve prior grants, including [Apache 2.0](LICENSE-APACHE-2.0.txt)
  for previously licensed code. Do not remove notices from [NOTICE.md](NOTICE.md)
  or edit the upstream [spektrafilm license](SPEKTRAFILM_LICENSE.txt).
- For profiles and LUTs, record sources, changes and applicable licenses in
  the [recipe change log](assets/recipes/v1/CHANGELOG.txt). Keep spektrafilm
  adaptations under CC BY-SA 4.0. Distinguish original model or grading work
  from reused elements, even in a single file.
