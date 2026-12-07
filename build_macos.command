#!/bin/bash
set -euo pipefail

cd "$(dirname "$0")"

echo "=============================================="
echo "  ChromaSampler — Build macOS (AU + VST3 + App)"
echo "=============================================="

# Ensure common Homebrew paths are on PATH when launched from Finder
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"

if ! command -v cmake >/dev/null 2>&1; then
    echo ""
    echo "[ERRORE] CMake non trovato."
    echo "Installalo con Homebrew:  brew install cmake"
    echo "Oppure scaricalo da:      https://cmake.org/download/"
    read -r -p "Premi Invio per chiudere..."
    exit 1
fi

if ! xcode-select -p >/dev/null 2>&1; then
    echo ""
    echo "[ERRORE] Xcode Command Line Tools non trovati."
    echo "Installali con:  xcode-select --install"
    read -r -p "Premi Invio per chiudere..."
    exit 1
fi

echo ""
echo "[1/4] Configurazione CMake (download automatico JUCE 8.0.9)..."
cmake -B build \
    -DCMAKE_BUILD_TYPE=Release \
    -DCHROMA_BUILD_TESTS=ON \
    -DCHROMA_COPY_PLUGIN_AFTER_BUILD=ON

echo ""
echo "[2/4] Compilazione AU + VST3 + Standalone..."
cmake --build build --parallel

echo ""
echo "[3/4] Esecuzione test DSP..."
ctest --test-dir build --output-on-failure

echo ""
echo "[4/4] Completato!"
echo "  - AU installato in:   ~/Library/Audio/Plug-Ins/Components/ChromaSampler.component"
echo "  - VST3 installato in: ~/Library/Audio/Plug-Ins/VST3/ChromaSampler.vst3"
echo "  - Standalone App:     $(pwd)/build/ChromaSampler_artefacts/Release/Standalone/ChromaSampler.app"
echo ""
echo "Avvio di ChromaSampler Standalone..."
open "build/ChromaSampler_artefacts/Release/Standalone/ChromaSampler.app"
