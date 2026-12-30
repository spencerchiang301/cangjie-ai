#!/usr/bin/env bash
# Build CangJieIM.app — run from platforms/macos/
set -euo pipefail

BUNDLE="CangJieIM.app"
BIN="CangJieIM"

echo "→ Compiling Swift..."
swift build -c release 2>&1

echo "→ Assembling app bundle..."
rm -rf "$BUNDLE"
mkdir -p "$BUNDLE/Contents/MacOS"
mkdir -p "$BUNDLE/Contents/Resources"

cp ".build/release/$BIN" "$BUNDLE/Contents/MacOS/"
cp "Sources/Info.plist"  "$BUNDLE/Contents/"

echo ""
echo "✓  Built $BUNDLE"
echo ""
echo "Install steps:"
echo "  1. sudo cp -r $BUNDLE /Library/Input\\ Methods/"
echo "  2. /System/Library/CoreServices/Input\\ Method\\ Kit.framework/Versions/A/Support/UserInputMethod -r"
echo "  3. System Settings → Keyboard → Input Sources → (+) → Chinese → 倉頡 AI"
echo ""
echo "Start the Rust daemon first (from repo root):"
echo "  cargo run --bin cangjie-daemon"
