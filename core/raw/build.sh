#!/bin/bash
# macOS host for the portable RAW5 decoder. Keep the pinned library and
# its headers separate from the much more frequently edited wrapper.
set -euo pipefail
cd "$(dirname "$0")/../.."
pin=42f89c165763272a5482a254c446337f8048e0df
zip=vendor/LibRaw-42f89c16.zip
echo "95a5c092fd12c16359b8a13afac58bf1b4aaad50e27d2c9221f275c496b79ca2  $zip" | shasum -a 256 -c -
export MACOSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-14.0}"
export COPYFILE_DISABLE=1
cache=build/raw-helper/LibRaw-$pin
mkdir -p build/raw-helper
dir=$(mktemp -d build/raw-helper/stage.XXXXXXXX)
trap 'rm -rf "$dir"' EXIT
# The pinned dependency also needs to be rebuilt after changing architecture,
# SDK or deployment target. Avoid relying on the archive's mtime alone.
flags=(-std=c++17 -O2 -w -DLIBRAW_NODLL)
stamp=build/raw-helper/libraw-config
{
    printf '%s\n' "$pin" "${flags[*]}" "$MACOSX_DEPLOYMENT_TARGET" "${SDKROOT:-}" "${DEVELOPER_DIR:-}"
    clang++ --version
    xcrun --sdk macosx --show-sdk-path
} > "$dir/config"
rebuild=false
if [[ ! -s build/libraw-koma.dylib ]] || ! cmp -s "$dir/config" "$stamp"; then
    rebuild=true
fi
if [[ ! -f "$cache/libraw/libraw.h" || "$rebuild" == true ]]; then
    unzip -q "$zip" -d "$dir"
    src="$dir/LibRaw-$pin"
    if [[ "$rebuild" == true ]]; then
        mkdir "$dir/objects"
        find "$src/src" -name '*.cpp' ! -name '.*' ! -name '*_ph.cpp' -print0 | xargs -0 -P "${KOMA_JOBS:-6}" -I '{}' bash -ec '
          src="$1"; out="$2"; file="$3"; shift 3
          name=${file#"$src/src/"}
          clang++ "$@" -I"$src" -c "$file" -o "$out/objects/${name//\//_}.o"
        ' _ "$src" "$dir" '{}' "${flags[@]}"
        clang++ -dynamiclib "$dir"/objects/*.o -install_name @rpath/libraw-koma.dylib -o "$dir/libraw-koma.dylib"
        mv "$dir/libraw-koma.dylib" build/libraw-koma.dylib
        mv "$dir/config" "$stamp"
    fi
    if [[ ! -f "$cache/libraw/libraw.h" ]]; then
        mkdir -p "$cache"
        cp -R "$src/libraw" "$cache/"
    fi
fi
# Honor the parent make jobserver when invoked by macos-dev.
if [[ "${MAKEFLAGS:-}" == *jobserver* ]]; then
    set --
else
    set -- -j "${KOMA_JOBS:-4}"
fi
make -C core/raw -f Makefile.macos LIBRAW_DIR="../../$cache" "$@" helper
