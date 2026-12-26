#!/bin/bash
# Package a signed Koma.app bundle together with offline verification,
# license notices, Agent client/skill, and documentation into a macOS ZIP archive.
set -euo pipefail
export COPYFILE_DISABLE=1
cd "$(dirname "$0")/../.."
title="$(plutil -extract CFBundleName raw app/Info.plist)"
version="$(plutil -extract CFBundleShortVersionString raw app/Info.plist)"
arch="$(uname -m)"
if [[ "$title" == "Koma" ]]; then
    name="Koma-${version}-macOS-${arch}"
    guide="docs/Release.md"
else
    release="${title#Koma }"
    name="Koma-${release}-Mac-Test"
    guide="docs/${release}.md"
fi
src="${1:-build/$title.app}"
out="${2:-build/release/$name.zip}"
if [[ -e "$out" || -L "$out" ]]; then echo '请选择尚不存在的输出路径' >&2; exit 1; fi
codesign --verify --strict --deep "$src"
for key in CFBundleIdentifier CFBundleName CFBundleShortVersionString CFBundleVersion KomaLibraryName; do
    if [[ "$(plutil -extract "$key" raw "$src/Contents/Info.plist")" != "$(plutil -extract "$key" raw app/Info.plist)" ]]; then
        echo "应用与当前工程不一致，请使用 $title 的构建包 ($key)" >&2
        exit 1
    fi
done
d=$(mktemp -d /tmp/koma-kit.XXXXXXXX)
trap 'rm -rf "$d"' EXIT
kit="$d/$name"
mkdir "$kit"
# AppleDouble sidecars on exFAT must not become unsigned resources on APFS.
rsync -a --exclude='._*' --exclude='.DS_Store' "$src/" "$kit/$title.app/"
cp -X app/tests/Check-Koma.command "$guide" tools/koma_agent.py skills/koma-darkroom/SKILL.md LICENSE NOTICE.md SPEKTRAFILM_LICENSE.txt "$kit/"
# Keep examples runnable directly inside the unpacked kit.
sed -e '/^## 构建与验证/,$d' \
    -e "s|../build/release/$title.app|$title.app|g" \
    -e "s|../build/当前版本/$title.app|$title.app|g" \
    -e "s|build/release/$title.app|$title.app|g" \
    -e "s|build/当前版本/$title.app|$title.app|g" \
    -e 's|../tools/koma_agent.py|koma_agent.py|g' \
    -e 's|../skills/koma-darkroom/SKILL.md|SKILL.md|g' \
    -e 's/from tools.koma_agent/from koma_agent/g' \
    -e 's/Koma 仓库根目录/解压目录/g' \
    -e 's/Koma 根目录/解压目录/g' docs/Agent.md > "$kit/Agent.md"
chmod 755 "$kit/Check-Koma.command"
codesign --verify --strict --deep "$kit/$title.app"
mkdir -p "$(dirname "$out")"
ditto -c -k --norsrc --keepParent "$kit" "$out"
ditto -x -k "$out" "$d/verified"
codesign --verify --strict --deep "$d/verified/$name/$title.app"
shasum -a 256 "$out"
