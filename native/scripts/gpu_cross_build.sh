#!/bin/sh
# Compila desde Linux los ejecutables de Windows del backend Direct3D 11:
# gpu_d3d11_selftest.exe, gpu_d3d11_demo.exe y aether_hlslc.exe.
# Necesita mingw-w64 con hilos posix (apt install mingw-w64) y CMake 3.20.
# Uso: native/scripts/gpu_cross_build.sh [carpeta de compilación]
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-"$here/../build-gpu-win"}
cmake -S "$here" -B "$build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$here/cmake/toolchains/mingw-w64-x86_64.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DAETHERUI_BUILD_TESTS=OFF -DAETHER_GPU_D3D11=ON
cmake --build "$build" --target gpu_d3d11_selftest gpu_d3d11_demo aether_hlslc
echo "listo: $build/gpu_d3d11_selftest.exe, $build/gpu_d3d11_demo.exe, $build/aether_hlslc.exe"
