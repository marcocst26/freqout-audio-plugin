#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build-macos"

echo "==> Configuring FreqOut Universal Binary (Apple Silicon + Intel) for macOS (AU + VST3 + Standalone)..."
cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="11.0" \
    -DFREQOUT_COPY_AFTER_BUILD=ON

echo "==> Building AU, VST3, Standalone, and DSP Test Suite..."
cmake --build "${BUILD_DIR}" --config Release --parallel

echo "==> Running DSP verification & real-time latency benchmark..."
"${BUILD_DIR}/FreqOutDspTests"

AU_PATH="${HOME}/Library/Audio/Plug-Ins/Components/FreqOut.component"
VST3_PATH="${HOME}/Library/Audio/Plug-Ins/VST3/FreqOut.vst3"

if [[ -d "${AU_PATH}" ]]; then
    echo "==> Ad-hoc signing AU bundle for Apple Silicon / Logic Pro..."
    codesign --force --deep --sign - "${AU_PATH}"
fi
if [[ -d "${VST3_PATH}" ]]; then
    echo "==> Ad-hoc signing VST3 bundle..."
    codesign --force --deep --sign - "${VST3_PATH}"
fi

echo "==> Refreshing macOS Audio Unit cache & validating with auval..."
killall -9 AudioComponentRegistrar 2>/dev/null || true
if command -v auval >/dev/null 2>&1; then
    auval -v aumf Fq01 FrqO
fi

echo ""
echo "Done! Installed plugins:"
echo "  AU:   ${AU_PATH}"
echo "  VST3: ${VST3_PATH}"
echo "Insert FreqOut at the START of your guitar chain (before your amp/overdrive) just like the real pedal!"
