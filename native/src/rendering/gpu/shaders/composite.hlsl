// Composición de una capa de opacidad (T6.3): la capa, ya pintada en su
// textura, se suma al destino con su opacidad en byte, canal a canal como la
// CPU: mul(src, op) + mul(dst, 255 - mul(src_a, op)). El primer término sale
// de aquí; el segundo es la mezcla ONE / INV_SRC_ALPHA.
// coverage.hlsli pide ae_data (discontinuo con radios); la composición no pinta bordes.
float ae_data(uint i) { return 0.0f; }

#include "coverage.hlsli"

Texture2D<float4> layer : register(t0);

cbuffer Frame : register(b0) {
  float2 target_size;
  uint first_shape;    // sin uso aquí
  uint layer_opacity;  // byte
};

float4 vs_main(uint vertex : SV_VertexID) : SV_Position {
  // Un triángulo que cubre todo el destino.
  float x = vertex == 1u ? 3.0f : -1.0f;
  float y = vertex == 2u ? -3.0f : 1.0f;
  return float4(x, y, 0.0f, 1.0f);
}

uint to_byte(float v) { return uint(floor(saturate(v) * 255.0f + 0.5f)); }

float4 ps_main(float4 position : SV_Position) : SV_Target {
  float4 t = layer.Load(int3(int(floor(position.x)), int(floor(position.y)), 0));
  AePixel p = ae_layer(to_byte(t.b), to_byte(t.g), to_byte(t.r), to_byte(t.a), layer_opacity);
  if (p.a == 0u && p.r == 0u && p.g == 0u && p.b == 0u) discard;
  return float4(float(p.r), float(p.g), float(p.b), float(p.a)) / 255.0f;
}
