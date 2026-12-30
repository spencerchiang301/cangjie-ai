#!/usr/bin/env bash
# 移除「倉頡 AI」輸入法
# 用法：
#   bash uninstall-macos.sh          # 移除輸入法（保留個人記憶庫）
#   bash uninstall-macos.sh --purge  # 連同個人記憶庫一併刪除
set -euo pipefail

PURGE=false
if [ "${1:-}" = "--purge" ]; then
    PURGE=true
fi

BUNDLE_NAME="CangJieIM.app"
INSTALL_DIR="$HOME/Library/Input Methods"
LEGACY_AGENT="$HOME/Library/LaunchAgents/com.cangjie-ai.daemon.plist"
CACHE_DIR="$HOME/Library/Caches/cangjie-ai"
DATA_DIR="$HOME/Library/Application Support/cangjie-ai"
UID_NUM="$(id -u)"

echo "→ 停止執行中的程序..."
if [ -f "$LEGACY_AGENT" ]; then
    launchctl bootout "gui/$UID_NUM" "$LEGACY_AGENT" 2>/dev/null || true
    rm -f "$LEGACY_AGENT"
fi
pkill -x CangJieIM 2>/dev/null || true
pkill -x cangjie-daemon 2>/dev/null || true

echo "→ 移除輸入法與暫存檔..."
rm -rf "$INSTALL_DIR/$BUNDLE_NAME"
rm -rf "$CACHE_DIR"
rm -f "$HOME/.local/bin/cangjie-daemon"

if [ "$PURGE" = true ]; then
    rm -rf "$DATA_DIR"
    echo "   ✓ 已連同個人記憶庫一併刪除"
else
    echo "   ✓ 已保留個人記憶庫：$DATA_DIR/memory.db"
    echo "     （若也要刪除，請執行：bash uninstall-macos.sh --purge）"
fi

if [ -d "/Library/Input Methods/$BUNDLE_NAME" ]; then
    echo "   ⚠ /Library/Input Methods/$BUNDLE_NAME 仍存在，如需移除請執行："
    echo "     sudo rm -rf \"/Library/Input Methods/$BUNDLE_NAME\""
fi

killall KeyboardSettings TextInputMenuAgent 2>/dev/null || true
echo ""
echo "✓ 已完成移除（如需從輸入法清單徹底清除，可至系統設定 → 鍵盤 → 編輯移除，或登出再登入）。"
