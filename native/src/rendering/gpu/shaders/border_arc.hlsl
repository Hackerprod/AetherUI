// Pixel shader de los grupos de bordes con radios y lados discontinuos
// (T6.4, cuarto paso): ps_border de shape.hlsl con el discontinuo medido en
// longitud de arco (coverage.hlsli, AE_ARC_MODE).
#define AE_ARC_MODE 1
#include "shape.hlsl"
