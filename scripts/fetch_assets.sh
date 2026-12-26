#!/bin/bash
# Verify (and download if absent) Koma's pinned third-party build assets:
#   1. LibRaw 42f89c16 source snapshot (LGPL-2.1) — shared across all 4 platforms
#   2. SkySegmentation CoreML FP16 package (MIT, 88 MB) — Apple platforms (macOS/iOS)
# Pass --libraw-only on Windows/Linux/Android hosts that do not require CoreML weights.
set -euo pipefail
cd "$(dirname "$0")/.."

LIBRAW_ONLY=0
if [[ "${1:-}" == "--libraw-only" ]]; then
    LIBRAW_ONLY=1
fi

LIBRAW_ZIP="vendor/LibRaw-42f89c16.zip"
LIBRAW_URL="https://codeload.github.com/LibRaw/LibRaw/zip/42f89c165763272a5482a254c446337f8048e0df"
LIBRAW_SHA="95a5c092fd12c16359b8a13afac58bf1b4aaad50e27d2c9221f275c496b79ca2"

SKY_REV="0072739591cf0074bfb5d57a32810e7085b15f4c"
SKY_BASE="https://huggingface.co/melmass/skyseg-coreml/resolve/${SKY_REV}"
SKY_DIR="vendor/skyseg"

fetch() {
    local url="$1" dest="$2"
    mkdir -p "$(dirname "$dest")"
    echo "Downloading $(basename "$dest")..."
    curl -fsSL --retry 3 "$url" -o "$dest.tmp"
    mv "$dest.tmp" "$dest"
}

if [[ ! -f "$LIBRAW_ZIP" ]]; then
    fetch "$LIBRAW_URL" "$LIBRAW_ZIP"
fi
echo "${LIBRAW_SHA}  ${LIBRAW_ZIP}" | shasum -a 256 -c -

if [[ "$LIBRAW_ONLY" -eq 1 ]]; then
    echo "LibRaw build asset verified (--libraw-only)."
    exit 0
fi

while read -r expected relpath; do
    [[ -n "$expected" ]] || continue
    target="${SKY_DIR}/${relpath}"
    if [[ ! -f "$target" ]]; then
        fetch "${SKY_BASE}/${relpath}" "$target"
    fi
done < "${SKY_DIR}/SHA256SUMS"

(cd "$SKY_DIR" && shasum -a 256 -c SHA256SUMS)
echo "All external build assets verified."
