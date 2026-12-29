#!/bin/bash
set -euo pipefail
caller="$PWD"
cd "$(dirname "$0")/../../.."
[[ $# -le 1 ]] || { echo "Usage: bash apps/macos/scripts/build.sh [new.app]" >&2; exit 2; }
title="$(plutil -extract CFBundleName raw apps/macos/Info.plist)"
if [[ $# -eq 1 && -n "$1" ]]; then
    dest="$1"
    [[ "$dest" == /* ]] || dest="$caller/$dest"
else
    dest="build/$title.app"
fi
if [[ -e "$dest" || -L "$dest" ]]; then echo "Choose a new bundle path: $dest" >&2; exit 1; fi
[[ "$dest" == *.app ]] || { echo "Expected a .app path" >&2; exit 2; }
mkdir -p build
export MACOSX_DEPLOYMENT_TARGET=14.0
export COPYFILE_DISABLE=1
if [[ ! -f vendor/LibRaw-42f89c16.zip || ! -f vendor/skyseg/SkySegmentation.mlpackage/Data/com.apple.CoreML/weights/weight.bin ]]; then
    bash scripts/fetch_assets.sh
fi
echo "95a5c092fd12c16359b8a13afac58bf1b4aaad50e27d2c9221f275c496b79ca2  vendor/LibRaw-42f89c16.zip" | shasum -a 256 -c -
make -C engine
if [[ ! -x build/koma-raw || ! -s build/libraw-koma.dylib || core/raw/main.cpp -nt build/koma-raw || core/raw/build.sh -nt build/koma-raw || vendor/LibRaw-42f89c16.zip -nt build/koma-raw ]]; then
    bash core/raw/build.sh
fi
make -C apps/macos binary
stage=$(mktemp -d /tmp/koma-build.XXXXXXXX)
trap 'rm -rf "$stage"' EXIT
bundle="$stage/$title.app"
c="$bundle/Contents"
r="$c/Resources"
mkdir -p "$c"/{MacOS,Helpers,Frameworks} "$r"/{web,Licenses,shaders,agent,cli,recipes/v1/spectral_luts}
(cd vendor/skyseg && shasum -a 256 -c SHA256SUMS)
clang++ -fobjc-arc apps/macos/scripts/compile_sky.mm -framework Foundation -framework CoreML -o "$stage/compile_sky"
"$stage/compile_sky" vendor/skyseg/SkySegmentation.mlpackage "$r/SkySegmentation.mlmodelc"
cp vendor/skyseg/LICENSE "$r/Licenses/SkySeg-LICENSE"
cp vendor/skyseg/SOURCE.md "$r/Licenses/SkySeg-SOURCE.md"
cp sdk/skills/koma-darkroom/SKILL.md scripts/install_agent_integration.py "$r/agent/"
cp scripts/koma_cli.py "$r/cli/koma"
chmod 755 "$r/agent/install_agent_integration.py" "$r/cli/koma"
cp apps/macos/Info.plist "$c/"
cp apps/macos/build/Koma "$c/MacOS/"
cp build/koma-raw "$c/Helpers/"
cp build/libraw-koma.dylib engine/build/libchromafilm_metal.dylib "$c/Frameworks/"
cp LICENSE LICENSE-APACHE-2.0.txt NOTICE.md SPEKTRAFILM_LICENSE.txt vendor/{SOURCE.md,LICENSE.LGPL,COPYRIGHT} "$r/Licenses/"
cp assets/recipes/v1/CHANGELOG.txt "$r/Licenses/Recipes-CHANGELOG.txt"
cp assets/recipes/v1/CHANGELOG.txt "$r/recipes/v1/"
cp apps/macos/build/Koma.icns "$r/"
# Compile layered macOS Tahoe Liquid Glass .icon into Assets.car when Xcode 26+ actool is available.
if [[ -d apps/macos/build/Koma.icon ]] && xcrun --find actool >/dev/null 2>&1; then
    if xcrun actool apps/macos/build/Koma.icon --compile "$r" --output-format human-readable-text \
        --app-icon Koma --include-all-app-icons --enable-on-demand-resources NO \
        --development-region zh_CN --target-device mac --minimum-deployment-target 14.0 \
        --platform macosx --output-partial-info-plist "$stage/icon-info.plist" >/dev/null 2>&1; then
        plutil -replace CFBundleIconName -string Koma "$c/Info.plist"
    fi
fi
cp ui/studio-web/{index.html,bridge_transport.js,i18n.js,app.js,scopes_curve.js,film_catalog.js,library_ui.js,viewport_zoom.js,compare_grid.js,agent_bridge.js,studio_tools.js,liquid_glass.js,styles.css,grading.js,grading.css,local.js,local.css,geometry.js,photo.js,photo.css} "$r/web/"
cp engine/shaders/metal/chromafilm_kernels.metal "$r/shaders/"
# Precompile Metal shaders into .metallib when full Xcode Metal toolchain is available (e.g., macOS CI / release builds)
if xcrun --find metal >/dev/null 2>&1 && xcrun --find metallib >/dev/null 2>&1; then
    if xcrun -sdk macosx metal -c -O2 -ffast-math -mmacosx-version-min=14.0 \
        engine/shaders/metal/chromafilm_kernels.metal -o "$stage/chromafilm_kernels.air" >/dev/null 2>&1 \
        && xcrun -sdk macosx metallib "$stage/chromafilm_kernels.air" -o "$r/shaders/chromafilm_kernels.metallib" >/dev/null 2>&1; then
        true
    fi
fi
cp assets/recipes/v1/*.json "$r/recipes/v1/"
cp assets/recipes/v1/spectral_luts/*.lut3d "$r/recipes/v1/spectral_luts/"
"${PYTHON:-python3}" -B - "$r" <<'PY'
import sys,json
from pathlib import Path
root=Path(sys.argv[1])/'recipes/v1'
ids={r['recipe_id'] for r in json.loads((root/'manifest.json').read_text())['recipes']}
ids.update('portra400_documentary_statusm1 gold200_vintage_statusm1 ektar100_vivid_statusm1 pro400h_airy_statusm1 acros100ii_bw_monom1 cinestill800t_cinema_night1 pro400h_airy_statusm2 acros100ii_bw_monom2'.split())
if len(ids)!=43 or any(not (root/(name+'.json')).stat().st_size or not (root/'spectral_luts'/(name+'.lut3d')).stat().st_size for name in ids):
    sys.exit('Missing recipe data')
PY
find "$bundle" \( -name '._*' -o -name '.DS_Store' \) -delete
for bin in "$c"/Frameworks/*.dylib "$c/Helpers/koma-raw" "$bundle"; do
    codesign --force --sign - "$bin"
done
codesign --verify --strict --deep "$bundle"
mkdir -p "$(dirname "$dest")"
mkdir "$dest"
cp -RX "$c" "$dest/"
find "$dest" \( -name '._*' -o -name '.DS_Store' \) -delete
codesign --verify --strict --deep "$dest"
echo "$dest"
