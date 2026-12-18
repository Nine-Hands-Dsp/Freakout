#!/bin/sh
# FreakOut (NINE HANDS | DSP) - compilation locale du VST3 sous macOS (Xcode + CMake 3.22+ + Git)
cd "$(dirname "$0")" || exit 1
cmake -B build -G Xcode ${1:+-DJUCE_DIR="$1"} && cmake --build build --config Release --parallel || { echo "ECHEC de la compilation"; exit 1; }
echo "Termine : build/FreakOut_artefacts/Release/VST3/FreakOut.vst3 -> copiez-le dans ~/Library/Audio/Plug-Ins/VST3"
