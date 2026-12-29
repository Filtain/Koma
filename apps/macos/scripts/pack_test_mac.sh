#!/bin/bash
# Package a signed Koma.app bundle together with offline verification,
# license notices, Agent client/skill, and documentation into a macOS ZIP archive.
set -euo pipefail
export COPYFILE_DISABLE=1
caller="$PWD"
cd "$(dirname "$0")/../../.."
title="$(plutil -extract CFBundleName raw apps/macos/Info.plist)"
version="$(plutil -extract CFBundleShortVersionString raw apps/macos/Info.plist)"
arch="$(uname -m)"
if [[ "$title" == "Koma" ]]; then
    name="Koma-${version}-macOS-${arch}"
    guide="docs/Release.md"
else
    release="${title#Koma }"
    name="Koma-${release}-Mac-Test"
    guide="docs/${release}.md"
fi
if [[ $# -ge 1 && -n "${1:-}" ]]; then
    src="$1"
    [[ "$src" == /* ]] || src="$caller/$src"
else
    src="build/$title.app"
fi
if [[ $# -ge 2 && -n "${2:-}" ]]; then
    out="$2"
    [[ "$out" == /* ]] || out="$caller/$out"
else
    out="build/release/$name.zip"
fi
if [[ -e "$out" || -L "$out" ]]; then echo '请选择尚不存在的输出路径' >&2; exit 1; fi
codesign --verify --strict --deep "$src"
for key in CFBundleIdentifier CFBundleName CFBundleShortVersionString CFBundleVersion KomaLibraryName; do
    if [[ "$(plutil -extract "$key" raw "$src/Contents/Info.plist")" != "$(plutil -extract "$key" raw apps/macos/Info.plist)" ]]; then
        echo "应用与当前工程不一致，请使用 $title 的构建包 ($key)" >&2
        exit 1
    fi
done
# A build with the same version may still carry the pre-transition license.
notices=(LICENSE LICENSE-APACHE-2.0.txt NOTICE.md SPEKTRAFILM_LICENSE.txt)
for notice in "${notices[@]}"; do
    if ! cmp -s "$notice" "$src/Contents/Resources/Licenses/$notice"; then
        echo "应用许可与当前工程不一致，请重新构建应用 ($notice)" >&2
        exit 1
    fi
done
d=$(mktemp -d /tmp/koma-kit.XXXXXXXX)
trap 'rm -rf "$d"' EXIT
kit="$d/$name"
mkdir "$kit"
# AppleDouble sidecars on exFAT must not become unsigned resources on APFS.
rsync -a --exclude='._*' --exclude='.DS_Store' "$src/" "$kit/$title.app/"
cp -X tests/macos/Check-Koma.command "$guide" sdk/python/koma_agent.py sdk/skills/koma-darkroom/SKILL.md scripts/install_agent_integration.py scripts/Install-Koma-Agents.command "${notices[@]}" "$kit/"
cp -X scripts/koma_cli.py "$kit/koma"
chmod 755 "$kit/Install-Koma-Agents.command" "$kit/install_agent_integration.py" "$kit/koma"
# Keep examples runnable directly inside the unpacked kit.
sed -e '/^## 构建与验证/,$d' \
    -e "s|../build/release/$title.app|$title.app|g" \
    -e "s|../build/当前版本/$title.app|$title.app|g" \
    -e "s|build/release/$title.app|$title.app|g" \
    -e "s|build/当前版本/$title.app|$title.app|g" \
    -e 's|../sdk/python/koma_agent.py|koma_agent.py|g' \
    -e 's|../sdk/skills/koma-darkroom/SKILL.md|SKILL.md|g' \
    -e 's|sdk/skills/koma-darkroom/SKILL.md|SKILL.md|g' \
    -e 's/from sdk.python.koma_agent/from koma_agent/g' \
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
