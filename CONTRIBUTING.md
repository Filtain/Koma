# Contributing to Koma

Thank you for your interest in contributing to **Koma**!

## Development Environment

- **OS**: macOS 14.0+ (Sonoma or newer), Apple Silicon recommended (Metal GPU)
- **Toolchain**: Xcode Command Line Tools (`clang++`, `xcrun metal`, `codesign`, `ditto`)
- **Python**: Python 3.10+ (with `Pillow` and `mcp>=1.12,<2` for full agent/MCP test coverage; [`uv`](https://docs.astral.sh/uv/) makes isolated test runs effortless)

## Building Locally

```bash
# Ensure optional external assets (SkySegmentation CoreML weights & LibRaw) are present and verified
bash scripts/fetch_assets.sh

# Build signed Koma.app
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
make core-test
# Or invoke CMake directly:
cmake -S . -B build/cmake-core && cmake --build build/cmake-core --parallel && ctest --test-dir build/cmake-core --output-on-failure
```

## Core Engineering Invariants

1. **Non-destructive by default**: Never overwrite user source photographs or silently mutate legacy catalog edits.
2. **Versioned render parity**: Render versions `v1`–`v7` are frozen for historical catalog compatibility. Any physical darkroom improvement must either preserve older render versions bit-for-bit or introduce a new `CF_RENDER_VERSION`.
3. **Strict agent contract**: All new MCP/CLI tools must validate arguments against strict JSON schemas, respect revision optimistic concurrency in live editor mode, and include automated test coverage.

## Licensing of Contributions

- **Source code contributions** are licensed under **Apache-2.0** (see [`LICENSE`](LICENSE)).
- **Modifications or additions to derived film profiles / LUTs under `assets/recipes/v1/`** are licensed under **CC BY-SA 4.0** (see [`SPEKTRAFILM_LICENSE.txt`](SPEKTRAFILM_LICENSE.txt)) and must be documented in [`assets/recipes/v1/CHANGELOG.txt`](assets/recipes/v1/CHANGELOG.txt).
- **Never** modify [`SPEKTRAFILM_LICENSE.txt`](SPEKTRAFILM_LICENSE.txt) or strip third-party attribution notices from [`NOTICE.md`](NOTICE.md).
