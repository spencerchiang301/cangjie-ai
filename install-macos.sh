#!/usr/bin/env bash
# 一鍵安裝 cangjie-ai 至 macOS（開發測試用）
# 用法：bash install-macos.sh
set -euo pipefail

REPO_DIR="$(cd "$(dirname "$0")" && pwd)"
BUNDLE_NAME="CangJieIM.app"
INSTALL_DIR="$HOME/Library/Input Methods"
LAUNCH_AGENTS_DIR="$HOME/Library/LaunchAgents"
DAEMON_LABEL="com.cangjie-ai.daemon"
CACHE_DIR="$HOME/Library/Caches/cangjie-ai"
DATA_DIR="$HOME/Library/Application Support/cangjie-ai"

echo "=============================="
echo " cangjie-ai macOS 安裝程式"
echo "=============================="
echo ""

# ── Step 1: 編譯 Rust daemon（release）──────────────────────────────────────
echo "→ [1/4] 編譯 Rust daemon..."
cd "$REPO_DIR"
cargo build --release --bin cangjie-daemon
mkdir -p "$HOME/.local/bin"
cp "$REPO_DIR/target/release/cangjie-daemon" "$HOME/.local/bin/cangjie-daemon"
DAEMON_BIN="$HOME/.local/bin/cangjie-daemon"
echo "   ✓ $DAEMON_BIN"

# ── Step 2: 用 xcodebuild 編譯 Swift 輸入法（自動簽名，含 provisioning profile）──
echo "→ [2/4] 用 Xcode 編譯並簽名輸入法..."
cd "$REPO_DIR/platforms/macos"
if command -v xcodegen >/dev/null 2>&1; then
    xcodegen generate >/dev/null
fi
BUILD_DIR="$PWD/build/Release"

xcodebuild -project CangJieIM.xcodeproj \
  -scheme CangJieIM \
  -configuration Release \
  build \
  CONFIGURATION_BUILD_DIR="$BUILD_DIR" \
  CODE_SIGN_STYLE=Automatic \
  2>&1 | grep -E "error:|BUILD SUCCEEDED|BUILD FAILED" || true

if [ ! -d "$BUILD_DIR/$BUNDLE_NAME" ]; then
    echo "   ✗ 編譯失敗，請在 Xcode 中確認 signing 設定"
    exit 1
fi
echo "   ✓ 編譯完成：$BUILD_DIR/$BUNDLE_NAME"

# ── Step 3: 安裝輸入法 ───────────────────────────────────────────────────────
echo "→ [3/4] 安裝至 $INSTALL_DIR..."
pkill -x CangJieIM 2>/dev/null || true
mkdir -p "$INSTALL_DIR"
rm -rf "$INSTALL_DIR/$BUNDLE_NAME"
cp -R "$BUILD_DIR/$BUNDLE_NAME" "$INSTALL_DIR/"
LSREG="/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"
"$LSREG" -u "$BUILD_DIR/$BUNDLE_NAME" 2>/dev/null || true
"$LSREG" -f -R -trusted "$INSTALL_DIR/$BUNDLE_NAME"
if [ -d "/Library/Input Methods/$BUNDLE_NAME" ]; then
    echo "   ⚠ 偵測到系統目錄存在舊版 /Library/Input Methods/$BUNDLE_NAME，請用 sudo rm -rf 移除以免衝突"
fi
swift -e "import Carbon; let url = URL(fileURLWithPath: \"$INSTALL_DIR/$BUNDLE_NAME\") as CFURL; _ = TISRegisterInputSource(url)" 2>/dev/null || true
echo "   ✓ 已安裝並登錄至 LaunchServices / TIS"

# ── Step 4: LaunchAgent（daemon 開機自動啟動）────────────────────────────────
echo "→ [4/4] 設定 daemon LaunchAgent..."
mkdir -p "$LAUNCH_AGENTS_DIR" "$CACHE_DIR" "$DATA_DIR"

cat > "$LAUNCH_AGENTS_DIR/$DAEMON_LABEL.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>$DAEMON_LABEL</string>
    <key>ProgramArguments</key>
    <array>
        <string>$DAEMON_BIN</string>
    </array>
    <key>EnvironmentVariables</key>
    <dict>
        <key>CANGJIE_TABLE</key>
        <string>$REPO_DIR/data/cangjie5.txt</string>
        <key>CANGJIE_PHRASES</key>
        <string>$REPO_DIR/data/phrases_zh_hant.txt</string>
        <key>CANGJIE_DB</key>
        <string>$DATA_DIR/memory.db</string>
        <key>CANGJIE_SOCKET</key>
        <string>$CACHE_DIR/daemon.sock</string>
    </dict>
    <key>RunAtLoad</key>
    <true/>
    <key>KeepAlive</key>
    <true/>
    <key>StandardOutPath</key>
    <string>$CACHE_DIR/daemon.log</string>
    <key>StandardErrorPath</key>
    <string>$CACHE_DIR/daemon.log</string>
</dict>
</plist>
PLIST

UID_NUM="$(id -u)"
launchctl bootout "gui/$UID_NUM" "$LAUNCH_AGENTS_DIR/$DAEMON_LABEL.plist" 2>/dev/null || true
pkill -x cangjie-daemon 2>/dev/null || true
launchctl bootstrap "gui/$UID_NUM" "$LAUNCH_AGENTS_DIR/$DAEMON_LABEL.plist"
echo "   ✓ daemon 已啟動（開機自動重啟）"

# ── 完成 ─────────────────────────────────────────────────────────────────────
echo ""
echo "=============================="
echo " 安裝完成！"
echo "=============================="
echo ""
echo "最後一步（手動）："
echo "  1. 登出再登入（或重新啟動）讓系統偵測到新輸入法"
echo "  2. 系統設定 → 鍵盤 → 輸入法來源 → (+)"
echo "     → 中文（繁體）→ 選「倉頡 AI」→ 加入"
echo ""
echo "確認 daemon 是否在跑："
echo "  tail -f $CACHE_DIR/daemon.log"
echo ""
echo "更新後只需重跑此腳本即可。"
