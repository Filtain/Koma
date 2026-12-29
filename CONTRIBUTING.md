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
