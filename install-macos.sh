#!/usr/bin/env bash
# 一鍵編譯並安裝「倉頡 AI」（自給自足版本，不需 Apple Developer 帳號，裝完可刪除此資料夾）
# 用法：bash install-macos.sh
set -euo pipefail

REPO_DIR="$(cd "$(dirname "$0")" && pwd)"
MACOS_DIR="$REPO_DIR/platforms/macos"
BUNDLE_NAME="CangJieIM.app"
INSTALL_DIR="$HOME/Library/Input Methods"
LEGACY_AGENT="$HOME/Library/LaunchAgents/com.cangjie-ai.daemon.plist"
CACHE_DIR="$HOME/Library/Caches/cangjie-ai"
DATA_DIR="$HOME/Library/Application Support/cangjie-ai"
SIGN_IDENTITY="${SIGN_IDENTITY:--}"

echo "=============================="
echo " 倉頡 AI (cangjie-ai) 安裝程式"
echo "=============================="
echo ""

# ── 前置檢查 ─────────────────────────────────────────────────────────────────
if ! command -v cargo >/dev/null 2>&1; then
    echo "✗ 找不到 Rust (cargo)。請先安裝：https://rustup.rs"
    echo "  curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh"
    exit 1
fi

if ! command -v swiftc >/dev/null 2>&1; then
    echo "✗ 找不到 Swift 編譯器。請先安裝 Xcode Command Line Tools："
    echo "  xcode-select --install"
    exit 1
fi

# ── Step 1: 編譯 Rust daemon（release）──────────────────────────────────────
echo "→ [1/4] 編譯 Rust daemon..."
cd "$REPO_DIR"
cargo build --release --bin cangjie-daemon
DAEMON_BIN="$REPO_DIR/target/release/cangjie-daemon"
echo "   ✓ $DAEMON_BIN"

# ── Step 2: 編譯 CangJieIM.app（支援 Xcode 或純 Command Line Tools）──────────
echo "→ [2/4] 編譯 macOS 輸入法..."
cd "$MACOS_DIR"
BUILD_DIR="$MACOS_DIR/build/Release"
APP_BUNDLE="$BUILD_DIR/$BUNDLE_NAME"
rm -rf "$APP_BUNDLE"
mkdir -p "$BUILD_DIR"

if xcodebuild -version >/dev/null 2>&1; then
    if command -v xcodegen >/dev/null 2>&1; then
        xcodegen generate >/dev/null
    fi
    xcodebuild -project CangJieIM.xcodeproj \
      -scheme CangJieIM \
      -configuration Release \
      build \
      CONFIGURATION_BUILD_DIR="$BUILD_DIR" \
      CODE_SIGN_STYLE=Manual \
      CODE_SIGN_IDENTITY="$SIGN_IDENTITY" \
      CODE_SIGNING_REQUIRED=NO \
      DEVELOPMENT_TEAM="" \
      2>&1 | grep -E "error:|BUILD SUCCEEDED|BUILD FAILED" || true
fi

# 若沒有安裝完整 Xcode（僅有 Command Line Tools），改用 swiftc 直接組裝 .app
if [ ! -d "$APP_BUNDLE" ]; then
    echo "   （改用 Command Line Tools swiftc 組裝 $BUNDLE_NAME）"
    mkdir -p "$APP_BUNDLE/Contents/MacOS" "$APP_BUNDLE/Contents/Resources"
    SDK_PATH="$(xcrun --show-sdk-path --sdk macosx)"
    ARCH="$(uname -m)"

    swiftc -O \
      -sdk "$SDK_PATH" \
      -target "${ARCH}-apple-macosx13.0" \
      -framework AppKit \
      -framework Carbon \
      -framework InputMethodKit \
      "$MACOS_DIR/Sources/App/DaemonSupervisor.swift" \
      "$MACOS_DIR/Sources/App/main.swift" \
      "$MACOS_DIR/Sources/Extension/CangJieInputController.swift" \
      "$MACOS_DIR/Sources/Extension/DaemonClient.swift" \
      -o "$APP_BUNDLE/Contents/MacOS/CangJieIM"

    # 展開 Info.plist 變數並寫入 bundle
    sed \
      -e 's/\$(EXECUTABLE_NAME)/CangJieIM/g' \
      -e 's/\$(PRODUCT_BUNDLE_IDENTIFIER)/com.cangjie-ai.inputmethod.CangJieIM/g' \
      "$MACOS_DIR/Plists/App-Info.plist" > "$APP_BUNDLE/Contents/Info.plist"
    printf 'APPL????' > "$APP_BUNDLE/Contents/PkgInfo"
    cp -R "$MACOS_DIR/Resources/"* "$APP_BUNDLE/Contents/Resources/"
fi

if [ ! -d "$APP_BUNDLE" ]; then
    echo "   ✗ 編譯失敗"
    exit 1
fi
echo "   ✓ 編譯完成：$APP_BUNDLE"

# ── Step 3: 內嵌 daemon 與詞庫進 App Bundle 並簽名 ───────────────────────────
echo "→ [3/4] 打包內建引擎、碼表與詞庫並簽名..."
RES_DIR="$APP_BUNDLE/Contents/Resources"
mkdir -p "$RES_DIR"
cp "$DAEMON_BIN" "$RES_DIR/cangjie-daemon"
chmod +x "$RES_DIR/cangjie-daemon"
cp "$REPO_DIR/data/cangjie5.txt" "$RES_DIR/cangjie5.txt"
cp "$REPO_DIR/data/phrases_zh_hant.txt" "$RES_DIR/phrases_zh_hant.txt"

codesign --force --sign "$SIGN_IDENTITY" "$RES_DIR/cangjie-daemon"
codesign --force --deep --sign "$SIGN_IDENTITY" "$APP_BUNDLE"
echo "   ✓ 已內嵌 cangjie-daemon、cangjie5.txt 與繁中詞庫"

# ── Step 4: 安裝至 ~/Library/Input Methods 並向系統登錄 ──────────────────────
echo "→ [4/4] 安裝並向 macOS 登錄輸入法..."
UID_NUM="$(id -u)"

# 若有舊版獨立 LaunchAgent，移除改由 CangJieIM.app 自行管理內嵌 daemon
if [ -f "$LEGACY_AGENT" ]; then
    launchctl bootout "gui/$UID_NUM" "$LEGACY_AGENT" 2>/dev/null || true
    rm -f "$LEGACY_AGENT"
fi
pkill -x CangJieIM 2>/dev/null || true
pkill -x cangjie-daemon 2>/dev/null || true

mkdir -p "$INSTALL_DIR" "$CACHE_DIR" "$DATA_DIR"
rm -rf "$INSTALL_DIR/$BUNDLE_NAME"
cp -R "$APP_BUNDLE" "$INSTALL_DIR/"

# 確保 LaunchServices 與 TIS 指向安裝目錄而非 build 目錄
LSREG="/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"
"$LSREG" -u "$APP_BUNDLE" 2>/dev/null || true
"$LSREG" -f -R -trusted "$INSTALL_DIR/$BUNDLE_NAME"

swift -e "import Carbon; let url = URL(fileURLWithPath: \"$INSTALL_DIR/$BUNDLE_NAME\") as CFURL; _ = TISRegisterInputSource(url)" 2>/dev/null || true
killall KeyboardSettings 2>/dev/null || true

if [ -d "/Library/Input Methods/$BUNDLE_NAME" ]; then
    echo ""
    echo "   ⚠ 偵測到系統目錄存在舊版 /Library/Input Methods/$BUNDLE_NAME"
    echo "     建議執行：sudo rm -rf \"/Library/Input Methods/$BUNDLE_NAME\""
fi
echo "   ✓ 已安裝至 $INSTALL_DIR/$BUNDLE_NAME"

# ── 完成 ─────────────────────────────────────────────────────────────────────
echo ""
echo "=============================="
echo " 安裝完成！"
echo "=============================="
echo ""
echo "啟用步驟："
echo "  1. 打開「系統設定」→「鍵盤」→ 文字輸入「編輯⋯」→ 左下角「+」"
echo "  2. 選「繁體中文」→「倉頡 AI」→「加入」"
echo "     （如果沒立刻出現，請登出再登入一次即可）"
echo ""
echo "個人詞頻與詞組記憶保存在："
echo "  $DATA_DIR/memory.db"
echo "（安裝完成後可直接刪除本專案原始碼資料夾，不影響使用。）"
