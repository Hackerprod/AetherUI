# Compilación cruzada para Windows x64 con MinGW-w64 (hilos posix) desde Linux.
# Uso: cmake -S native -B build-win -DCMAKE_TOOLCHAIN_FILE=native/cmake/toolchains/mingw-w64-x86_64.cmake
# En Debian/Ubuntu: apt install mingw-w64 (trae d3d11.h, dxgi1_2.h y las
# bibliotecas de importación de d3d11, dxgi y d3dcompiler).
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc-posix)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++-posix)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
