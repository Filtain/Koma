#!/bin/bash
# Offline smoke test. Requires only the packaged app and macOS system utilities.
set -Eeuo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
unset PYTHONHOME PYTHONPATH CHROMAFILM_UI_CMD CHROMAFILM_RECIPE
caller=$PWD
cd "$(dirname "$0")"
app="${1:-$PWD/Koma.app}"
[[ "$app" == /* ]] || app="$caller/$app"
d=$(mktemp -d /tmp/koma-check.XXXXXXXX)
echo "本机自检目录 $d"
exec > >(tee "$d/result.txt") 2>&1
trap 'echo "自检未通过，请查看上面的错误和本机自检目录。"' ERR
sw_vers -productVersion
uname -m
codesign --verify --strict --deep "$app"
# Verify the packaged CLI before starting a GUI, without opening an editor
# connection or touching any personal user library.
echo '{"name":"koma_describe"}' | "$app/Contents/MacOS/Koma" --agent "$d" "$d" > "$d/version.json"
test "$(plutil -extract appName raw "$d/version.json")" = 'Koma'
test "$(plutil -extract appVersion raw "$d/version.json")" = '1.3.0'
test "$(plutil -extract build raw "$d/version.json")" = '118'
test "$(plutil -extract renderVersion raw "$d/version.json")" = '8'
test "$(plutil -extract apiVersion raw "$d/version.json")" = '1'
echo 'PASS Koma 1.3.0 (118) · 显影 v8 · Agent API v1'
sips -s format png "$app/Contents/Resources/Koma.icns" --out "$d/chart.png" >/dev/null
run_check() {
    local name="$1"
    shift
    CHROMAFILM_LIBRARY_DIR="$d/store" CHROMAFILM_WAIT_MS=8000 CHROMAFILM_SNAPSHOT_OUT="$d/$name.png" \
        "$app/Contents/MacOS/Koma" "$@" >"$d/$name.log" 2>&1
    test -s "$d/$name.png"
    grep -q '"imgLoaded":true' "$d/$name.log"
    grep -q '"histReady":true' "$d/$name.log"
    test "$(sqlite3 -readonly "$d/store/library.sqlite" 'SELECT count(*) FROM photos;')" = 1
    echo "PASS $name"
}
run_check import "$d/chart.png"
run_check reopen
backups=("$d/store/Backups/main/"Auto-*.sqlite)
test -s "${backups[0]}"
test "$(sqlite3 -readonly "${backups[0]}" 'PRAGMA integrity_check; SELECT count(*) FROM photos;')" = $'ok\n1'
echo "PASS 图库备份、签名、导入、Metal 预览和重开。未读取个人图库。"
