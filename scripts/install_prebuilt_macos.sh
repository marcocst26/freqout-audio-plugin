#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
AU_SRC="${SCRIPT_DIR}/FreqOut.component"
VST3_SRC="${SCRIPT_DIR}/FreqOut.vst3"
APP_SRC="${SCRIPT_DIR}/FreqOut.app"

AU_DST="${HOME}/Library/Audio/Plug-Ins/Components"
VST3_DST="${HOME}/Library/Audio/Plug-Ins/VST3"

mkdir -p "${AU_DST}" "${VST3_DST}"

if [[ -d "${AU_SRC}" ]]; then
    echo "==> Installing Audio Unit (AU) to ${AU_DST}/FreqOut.component..."
    rm -rf "${AU_DST}/FreqOut.component"
    cp -R "${AU_SRC}" "${AU_DST}/"
    xattr -cr "${AU_DST}/FreqOut.component" 2>/dev/null || true
    codesign --force --deep --sign - "${AU_DST}/FreqOut.component"
fi

if [[ -d "${VST3_SRC}" ]]; then
    echo "==> Installing VST3 to ${VST3_DST}/FreqOut.vst3..."
    rm -rf "${VST3_DST}/FreqOut.vst3"
    cp -R "${VST3_SRC}" "${VST3_DST}/"
    xattr -cr "${VST3_DST}/FreqOut.vst3" 2>/dev/null || true
    codesign --force --deep --sign - "${VST3_DST}/FreqOut.vst3"
fi

if [[ -d "${APP_SRC}" ]]; then
    xattr -cr "${APP_SRC}" 2>/dev/null || true
    codesign --force --deep --sign - "${APP_SRC}" 2>/dev/null || true
fi

echo "==> Refreshing macOS Audio Unit cache..."
killall -9 AudioComponentRegistrar 2>/dev/null || true

if command -v auval >/dev/null 2>&1; then
    echo "==> Validating Audio Unit (auval)..."
    auval -v aumf Fq01 FrqO || true
fi

echo ""
echo "Installed FreqOut successfully! Restart your DAW to scan the new AU & VST3 plugins."
