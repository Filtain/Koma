#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
pin=42f89c165763272a5482a254c446337f8048e0df
zip=vendor/LibRaw-42f89c16.zip
echo "95a5c092fd12c16359b8a13afac58bf1b4aaad50e27d2c9221f275c496b79ca2  $zip" | shasum -a 256 -c -
mkdir -p build
dir=$(mktemp -d build/raw.XXXXXXXX)
unzip -q "$zip" -d "$dir"
src="$dir/LibRaw-$pin"
mkdir "$dir/objects"
export MACOSX_DEPLOYMENT_TARGET=14.0
find "$src/src" -name '*.cpp' ! -name '.*' ! -name '*_ph.cpp' -print0 | xargs -0 -P 6 -n 1 bash -ec '
  name=${3#"$1/src/"}
  clang++ -std=c++17 -O2 -w -DLIBRAW_NODLL -I"$1" -c "$3" -o "$2/objects/${name//\//_}.o"
' _ "$src" "$dir"
clang++ -dynamiclib "$dir"/objects/*.o -install_name @rpath/libraw-koma.dylib -o build/libraw-koma.dylib
clang++ -std=c++17 -O2 -I"$src" core/raw/main.cpp build/libraw-koma.dylib -framework Accelerate -Wl,-rpath,@executable_path/../Frameworks -o build/koma-raw
