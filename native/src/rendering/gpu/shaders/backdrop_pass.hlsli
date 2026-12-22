// Lo que comparten los shaders del filtro de fondo (T6.11): las constantes de la
// pasada, gpu::BackdropConstants (gpu/backdrop_passes.h), y su textura de entrada.
cbuffer Backdrop : register(b1) {
  int4 bd_source;       // celda del texel (0, 0) de la entrada; tamaño de la superficie o 0
  int4 bd_target;       // celda del píxel (0, 0) del destino; radio; reducción
  int4 bd_counts;       // pasos de color
  float4 bd_weight[4];  // pesos de la gaussiana
  float4 bd_color[48];  // matrices de los pasos de color, tres filas cada una
};
Texture2D<float4> bd_texture : register(t0);

struct AeTexel { float b; float g; float r; float a; };

AeTexel ae_bd_load(int x, int y) {
  float4 v = bd_texture.Load(int3(x, y, 0));
  AeTexel t;
  t.b = v.b; t.g = v.g; t.r = v.r; t.a = v.a;
  return t;
}
float ae_bd_weight(int k) { return bd_weight[uint(k) >> 2][uint(k) & 3u]; }
float ae_bd_color(int step, int line_, int column) { return bd_color[step * 3 + line_][column]; }

#include "backdrop.hlsli"

AeSource bd_input() {
  AeSource s;
  s.x = bd_source.x; s.y = bd_source.y; s.width = bd_source.z; s.height = bd_source.w;
  return s;
}
float4 bd_output(AeTexel t) { return float4(t.r, t.g, t.b, t.a); }
