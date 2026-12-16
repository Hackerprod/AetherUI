// Figuras del backend GPU (T6.3, T6.4): rellenos y trazos con o sin esquinas
// y grupos de bordes con o sin radios.
//
// Una llamada dibuja un tramo de figuras: una tira de cuatro vértices por
// figura (dos triángulos) sobre su caja de píxeles, con los datos de la figura
// como atributos por instancia (D3D11_INPUT_PER_INSTANCE_DATA), que el pixel
// shader recibe sin interpolar. El pixel shader calcula la cobertura con la
// misma función que la CPU (coverage.hlsli) y devuelve el color
// premultiplicado; la mezcla ONE / INV_SRC_ALPHA de la GPU hace
// src + dst * (255 - sa) / 255.
//
// Los atributos siguen el layout de gpu::ShapeInstance (draw_list.h), en el
// mismo orden; el input layout de d3d11/d3d11_device.cpp los nombra.
#include "coverage.hlsli"

// Datos por grupo que no caben en la instancia (gpu::DrawList::data): una
// fila de 1024 texels de 4 float tras otra (gpu::data_width).
Texture2D<float4> data : register(t1);

float4 fetch(uint i) { return data.Load(int3(int(i & 1023u), int(i >> 10), 0)); }

cbuffer Frame : register(b0) {
  float2 target_size;  // píxeles del destino
  uint first_shape;    // sin uso aquí
  uint layer_opacity;  // sin uso aquí
};

struct Shape {
  float4 rect : RECT;
  float4 original : ORIGINAL;
  float4 radii_x : RADII_X;
  float4 radii_y : RADII_Y;
  float4 inner : INNER;
  float4 inner_original : INNER_ORIGINAL;
  float4 inner_radii_x : INNER_RADII_X;
  float4 inner_radii_y : INNER_RADII_Y;
  uint4 color : COLOR;  // b, g, r, a
  uint4 flags : FLAGS;  // x: esquinas exteriores, y: esquinas del hueco, z: tipo, w: estilos
  int4 box : BOX;       // x0, y0, x1, y1
};

struct VsOut {
  float4 position : SV_Position;
  nointerpolation float4 rect : RECT;
  nointerpolation float4 original : ORIGINAL;
  nointerpolation float4 radii_x : RADII_X;
  nointerpolation float4 radii_y : RADII_Y;
  nointerpolation float4 inner : INNER;
  nointerpolation float4 inner_original : INNER_ORIGINAL;
  nointerpolation float4 inner_radii_x : INNER_RADII_X;
  nointerpolation float4 inner_radii_y : INNER_RADII_Y;
  nointerpolation uint4 color : COLOR;
  nointerpolation uint4 flags : FLAGS;
  nointerpolation int4 box : BOX;
};

VsOut vs_main(Shape s, uint vertex : SV_VertexID) {
  VsOut o;
  // Tira: 0 arriba izq., 1 arriba der., 2 abajo izq., 3 abajo der.
  float x = (vertex & 1u) != 0u ? float(s.box.z) : float(s.box.x);
  float y = (vertex & 2u) != 0u ? float(s.box.w) : float(s.box.y);
  o.position = float4(x / target_size.x * 2.0f - 1.0f, 1.0f - y / target_size.y * 2.0f, 0.0f, 1.0f);
  o.rect = s.rect;
  o.original = s.original;
  o.radii_x = s.radii_x;
  o.radii_y = s.radii_y;
  o.inner = s.inner;
  o.inner_original = s.inner_original;
  o.inner_radii_x = s.inner_radii_x;
  o.inner_radii_y = s.inner_radii_y;
  o.color = s.color;
  o.flags = s.flags;
  o.box = s.box;
  return o;
}

AeRect to_rect(float4 v) { return ae_rect(v.x, v.y, v.z, v.w); }

AeCorners to_corners(float4 x, float4 y) {
  AeCorners c;
  c.x0 = x.x; c.x1 = x.y; c.x2 = x.z; c.x3 = x.w;
  c.y0 = y.x; c.y1 = y.y; c.y2 = y.z; c.y3 = y.w;
  return c;
}

AeBorder to_border(VsOut s) {
  AeBorder g;
  g.rect = to_rect(s.rect);
  g.outer = to_rect(s.original);
  g.inner = to_rect(s.inner_original);
  g.t0 = s.inner.x; g.t1 = s.inner.y; g.t2 = s.inner.z; g.t3 = s.inner.w;
  float4 c0 = fetch(s.color.x), c1 = fetch(s.color.x + 1u), c2 = fetch(s.color.x + 2u), c3 = fetch(s.color.x + 3u);
  g.b0 = c0.x; g.g0 = c0.y; g.r0 = c0.z; g.a0 = c0.w;
  g.b1 = c1.x; g.g1 = c1.y; g.r1 = c1.z; g.a1 = c1.w;
  g.b2 = c2.x; g.g2 = c2.y; g.r2 = c2.z; g.a2 = c2.w;
  g.b3 = c3.x; g.g3 = c3.y; g.r3 = c3.z; g.a3 = c3.w;
  g.styles = s.flags.w;
  g.oc = to_corners(s.radii_x, s.radii_y);
  g.ic = to_corners(s.inner_radii_x, s.inner_radii_y);
  g.curved = s.flags.x;
  return g;
}

float4 ps_main(VsOut s) : SV_Target {
  int px = int(floor(s.position.x));
  int py = int(floor(s.position.y));
  float x = float(px - s.box.x), y = float(py - s.box.y);
  AePixel p;
  [branch] if (s.flags.z == 1u) {
    p = ae_border_shade(to_border(s), x, y);
  } else {
    AeShape a;
    a.rect = to_rect(s.rect);
    a.original = to_rect(s.original);
    a.outer = to_corners(s.radii_x, s.radii_y);
    a.outer_rounded = s.flags.x;
    a.inner = to_rect(s.inner);
    a.inner_original = to_rect(s.inner_original);
    a.hole = to_corners(s.inner_radii_x, s.inner_radii_y);
    a.inner_rounded = s.flags.y;
    a.b = s.color.x;
    a.g = s.color.y;
    a.r = s.color.z;
    a.a = s.color.w;
    p = ae_shade(a, x, y);
  }
  if (p.a == 0u) discard;
  return float4(float(p.r), float(p.g), float(p.b), float(p.a)) / 255.0f;
}
