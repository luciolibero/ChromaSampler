#!/bin/bash
set -euo pipefail

cd "$(dirname "$0")"

# If running on an Apple Silicon Mac inside a Rosetta (x86_64) shell, re-launch natively as arm64
IS_APPLE_SILICON="$(sysctl -n hw.optional.arm64 2>/dev/null || echo 0)"
if [ "$IS_APPLE_SILICON" = "1" ] && [ "$(uname -m)" != "arm64" ]; then
    exec /usr/bin/arch -arm64 /bin/bash "$0" "$@"
fi

echo "=============================================="
echo "  ChromaSampler — Build macOS (AU + VST3 + App)"
echo "=============================================="

# Prefer native ARM64 Homebrew and CMake.app over Intel /usr/local/bin
export PATH="/opt/homebrew/bin:/Applications/CMake.app/Contents/bin:/usr/local/bin:$PATH"

CMAKE_BIN=""
for candidate in \
    "/opt/homebrew/bin/cmake" \
    "/Applications/CMake.app/Contents/bin/cmake" \
    "$(command -v cmake 2>/dev/null || true)"; do
    if [ -n "$candidate" ] && [ -x "$candidate" ]; then
        CMAKE_BIN="$candidate"
        break
    fi
done

if [ -z "$CMAKE_BIN" ]; then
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

# Clean previous failed CMake cache if build never completed
if [ -d build ] && [ ! -f build/Makefile ] && [ ! -f build/build.ninja ]; then
    echo "Pulizia cache CMake precedente..."
    rm -rf build
fi

EXTRA_CMAKE_ARGS=()

# Workaround if only an Intel (x86_64) CMake binary is installed on Apple Silicon:
# avoid x86_64 xcrun shim failure (libxcrun.dylib missing x86_64 slice)
if [ "$IS_APPLE_SILICON" = "1" ] && ! file "$CMAKE_BIN" | grep -q "arm64"; then
    echo "Rilevato CMake x86_64 su Mac Apple Silicon ($CMAKE_BIN): attivo bridge nativo arm64..."
    mkdir -p build
    MAKE_WRAPPER="$(pwd)/build/arm64_make.sh"
    cat > "$MAKE_WRAPPER" <<'EOF'
#!/bin/sh
exec /usr/bin/arch -arm64 /usr/bin/make "$@"
EOF
    chmod +x "$MAKE_WRAPPER"

    SDK_PATH="$(/usr/bin/arch -arm64 xcrun --show-sdk-path)"
    CC_BIN="$(/usr/bin/arch -arm64 xcrun -f clang)"
    CXX_BIN="$(/usr/bin/arch -arm64 xcrun -f clang++)"

    EXTRA_CMAKE_ARGS+=(
        "-DCMAKE_MAKE_PROGRAM=$MAKE_WRAPPER"
        "-DCMAKE_C_COMPILER=$CC_BIN"
        "-DCMAKE_CXX_COMPILER=$CXX_BIN"
        "-DCMAKE_OSX_SYSROOT=$SDK_PATH"
        "-DCMAKE_OSX_ARCHITECTURES=arm64"
    )
fi

echo ""
echo "[1/4] Configurazione CMake (download automatico JUCE 8.0.9)..."
"$CMAKE_BIN" -B build \
    -DCMAKE_BUILD_TYPE=Release \
    -DCHROMA_BUILD_TESTS=ON \
    -DCHROMA_COPY_PLUGIN_AFTER_BUILD=ON \
    "${EXTRA_CMAKE_ARGS[@]}"

echo ""
echo "[2/4] Compilazione AU + VST3 + Standalone..."
if [ "$IS_APPLE_SILICON" = "1" ] && ! file "$CMAKE_BIN" | grep -q "arm64"; then
    /usr/bin/arch -arm64 /usr/bin/make -C build -j"$(sysctl -n hw.ncpu)"
else
    "$CMAKE_BIN" --build build --parallel
fi

echo ""
echo "[3/4] Esecuzione test DSP..."
./build/ChromaSamplerTests_artefacts/Release/ChromaSamplerTests

echo ""
echo "[4/4] Completato!"
echo "  - AU installato in:   ~/Library/Audio/Plug-Ins/Components/ChromaSampler.component"
echo "  - VST3 installato in: ~/Library/Audio/Plug-Ins/VST3/ChromaSampler.vst3"
echo "  - Standalone App:     $(pwd)/build/ChromaSampler_artefacts/Release/Standalone/ChromaSampler.app"
echo ""
echo "Avvio di ChromaSampler Standalone..."
open "build/ChromaSampler_artefacts/Release/Standalone/ChromaSampler.app"
