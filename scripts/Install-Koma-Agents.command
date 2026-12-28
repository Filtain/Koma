#!/bin/bash
# Double-clickable guided installer for Koma AI Agent / MCP integration on macOS.
# Automatically detects WorkBuddy, DeepSeek Harness (DSH NEXT), Claude, Cursor, Codex & Doubao.
set -euo pipefail
cd "$(dirname "$0")"

APP=""
for cand in "./Koma.app" "/Applications/Koma.app" "./build/Koma.app" "./build/release/Koma.app"; do
    if [[ -x "$cand/Contents/MacOS/Koma" ]]; then
        APP="$cand"
        break
    fi
done
if [[ -z "$APP" ]]; then
    echo "未找到 Koma.app，请将 Koma.app 放在本目录或 /Applications 后重试。"
    exit 1
fi

INSTALLER=""
for cand in "./install_agent_integration.py" "$APP/Contents/Resources/agent/install_agent_integration.py" "./scripts/install_agent_integration.py"; do
    if [[ -f "$cand" ]]; then
        INSTALLER="$cand"
        break
    fi
done
if [[ -z "$INSTALLER" ]]; then
    echo "未找到 install_agent_integration.py。"
    exit 1
fi

echo "================================================================"
echo "  Koma 物理胶片暗房 · AI 助手一键接入向导"
echo "  支持：WorkBuddy / DeepSeek Harness / 豆包工作台 / Claude / Cursor / Codex"
echo "================================================================"
echo ""
echo "当前 Koma 应用：$APP"
echo ""
echo "请选择你的大模型能力类型（直接回车选 1）："
echo "  [1] 视觉多模态模型（推荐，效果最佳：同时读曲线/色偏数据 + 亲自看成片与对比图）"
echo "  [2] 纯文本无视觉模型（效果受限：仅靠曲线/直方图数值分析，看不到实际画面）"
read -r -p "输入选项 [1/2] (默认 1): " MODE_CHOICE || MODE_CHOICE="1"
IMG_FLAG="--include-images"
if [[ "${MODE_CHOICE:-1}" == "2" ]]; then
    IMG_FLAG="--no-images"
fi

echo ""
echo "正在自动检测本机已安装的 AI 客户端并无损写入配置（原配置自动备份为 *.bak-koma）..."
python3 "$INSTALLER" \
    --app "$APP" \
    --input "$HOME/Pictures/Koma-Input" \
    --output "$HOME/Pictures/Koma-Output" \
    --client auto \
    "$IMG_FLAG"

if [[ -f "$APP/Contents/Resources/cli/koma" ]]; then
    echo ""
    echo "正在安装 Koma 命令行工具到 ~/.local/bin/koma ..."
    python3 "$APP/Contents/Resources/cli/koma" --app "$APP" install-cli || true
fi

echo ""
echo "安装完成！"
echo "• 照片放入目录：$HOME/Pictures/Koma-Input"
echo "• 成片输出目录：$HOME/Pictures/Koma-Output"
echo "• 命令行操控：直接运行 koma doctor / koma stocks / koma auto-grade photo.jpg -o out.jpg"
echo "• DeepSeek Harness（DSH NEXT）会自动热加载；WorkBuddy / Claude / Cursor / Codex / Gemini / OpenCode 重启后生效。"
echo "• 如需接入豆包工作台，可在 Koma 菜单栏点击「文件 → 启动本地 HTTP MCP 服务」。"
echo ""
read -r -p "按回车键关闭窗口..." _ || true
