// Puente C++ para las cabeceras .hlsli compartidas con los shaders (T6.3).
//
// Las funciones de cobertura del backend GPU se escriben una sola vez, en un
// subconjunto de HLSL que también es C++ válido con estas definiciones:
// escalares float y uint, structs, if, for y llamadas. Nada de vectores,
// swizzles, `inout` ni semánticas. Así el emulador de Linux (gpu/emulator.h)
// ejecuta exactamente las mismas operaciones que el pixel shader, en el mismo
// tipo (float de 32 bits), y las pruebas de Linux comparan esa emulación con
// el backend de CPU antes de que exista una GPU donde probar.
#ifndef AETHER_RENDERING_GPU_HLSL_COMPAT_H
#define AETHER_RENDERING_GPU_HLSL_COMPAT_H
#include <cmath>
#include <cstdint>
namespace aether::rendering::gpu::hlsl {
using uint = std::uint32_t;
inline float floor(float v) noexcept { return std::floor(v); }
inline float ceil(float v) noexcept { return std::ceil(v); }
inline float min(float a, float b) noexcept { return a < b ? a : b; }
inline float max(float a, float b) noexcept { return a > b ? a : b; }
inline uint min(uint a, uint b) noexcept { return a < b ? a : b; }
inline uint max(uint a, uint b) noexcept { return a > b ? a : b; }
inline float clamp(float v, float lo, float hi) noexcept { return min(max(v, lo), hi); }
inline float abs(float v) noexcept { return std::fabs(v); }
inline float sqrt(float v) noexcept { return std::sqrt(v); }
inline float exp(float v) noexcept { return std::exp(v); }
inline float sin(float v) noexcept { return std::sin(v); }
inline float cos(float v) noexcept { return std::cos(v); }
inline float saturate(float v) noexcept { return clamp(v, 0.0f, 1.0f); }
} // namespace aether::rendering::gpu::hlsl
#define AE_LOOP
#define AE_BRANCH
#define AE_INLINE inline
#endif
