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
// Datos por grupo que no caben en la instancia (gpu::DrawList::data): una
// fila de 1024 texels de 4 float tras otra (gpu::data_width).
Texture2D<float4> data : register(t1);

float4 fetch(uint i) { return data.Load(int3(int(i & 1023u), int(i >> 10), 0)); }

// El float i de DrawList::data (coverage.hlsli, discontinuo con radios).
float ae_data(uint i) {
  float4 v = fetch(i >> 2);
  uint c = i & 3u;
  return c == 0u ? v.x : c == 1u ? v.y : c == 2u ? v.z : v.w;
}

// T6.5: atlas de glifos A8 (gpu::GlyphAtlas), una página por capa del array.
Texture2DArray<float> atlas : register(t2);
uint ae_atlas(uint page, uint x, uint y) { return uint(atlas.Load(int4(int(x), int(y), int(page), 0)) * 255.0f + 0.5f); }
#define AE_ATLAS 1

// T6.8: atlas de imágenes (gpu::ImageAtlas), RGBA8_UNORM con los bytes B, G,
// R, A de la imagen tal cual, una página por capa.
Texture2DArray<float4> images : register(t3);
uint ae_image_texel(uint page, uint x, uint y) {
  float4 c = images.Load(int4(int(x), int(y), int(page), 0));
  return uint(c.x * 255.0f + 0.5f) | (uint(c.y * 255.0f + 0.5f) << 8u) | (uint(c.z * 255.0f + 0.5f) << 16u) |
         (uint(c.w * 255.0f + 0.5f) << 24u);
}
#define AE_IMAGES 1

#include "coverage.hlsli"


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
  uint4 clip : CLIP;    // recortes redondeados: registro, curvas, origen (int)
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
  nointerpolation uint4 clip : CLIP;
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
  o.clip = s.clip;
  return o;
}

AeRect to_rect(float4 v) { return ae_rect(v.x, v.y, v.z, v.w); }

// gpu::ShapeInstance::clip (no_clip: sin recorte redondeado).
AeClip to_clip(uint4 c) {
  AeClip k;
  k.record = c.x;
  k.count = c.x == 4294967295u ? 0u : c.y;
  k.ox = float(int(c.z));
  k.oy = float(int(c.w));
  return k;
}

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
  // flags.y: bit 0, el registro lleva tras los colores la geometría de
  // rounded_dash; bit 1, tras ella (o tras los colores) los discos de
  // rounded_dot.
  g.dash = (s.flags.y & 1u) != 0u ? (s.color.x + 4u) * 4u : AE_NO_DASH;
  g.clip = to_clip(s.clip);
  g.dot = (s.flags.y & 2u) != 0u ? (s.color.x + 4u + ((s.flags.y & 1u) != 0u ? AE_DASH_TEXELS : 0u)) * 4u : AE_NO_DASH;
  return g;
}

// Seis pixel shaders sobre el mismo vertex shader (T6.9: cada uno de los tres
// también con AE_CLIP_MODE 1, desde shape_clip.hlsl y border_arc_clip.hlsl,
// para las figuras bajo recorte redondeado): ps_main para rellenos y
// trazos, ps_border para grupos de bordes (ShapeKind::border, flags.z == 1)
// y el mismo ps_border compilado desde border_arc.hlsl (AE_ARC_MODE 1) para
// los grupos con radios y lados discontinuos (longitud de arco) o punteados
// (discos de rounded_dot), flags.y != 0. Con uno solo, el código más pesado le cuesta registros y
// ocupación a cada píxel de lo más común, y una GPU que ejecuta las dos ramas
// (llvmpipe bajo Wine) lo paga entero; el dispositivo parte cada tramo de
// figuras en tramos de un solo tipo (d3d11_device.cpp).
float4 color_of(AePixel p) {
  if (p.a == 0u) discard;
  return float4(float(p.r), float(p.g), float(p.b), float(p.a)) / 255.0f;
}

float4 ps_border(VsOut s) : SV_Target {
  int px = int(floor(s.position.x));
  int py = int(floor(s.position.y));
  float x = float(px - s.box.x), y = float(py - s.box.y);
  return color_of(ae_border_shade(to_border(s), x, y));
}

float4 ps_main(VsOut s) : SV_Target {
  int px = int(floor(s.position.x));
  int py = int(floor(s.position.y));
  float x = float(px - s.box.x), y = float(py - s.box.y);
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
  a.clip = to_clip(s.clip);
  return color_of(ae_shade(a, x, y));
}

// T6.6: rellenos con degradado lineal (ShapeKind::gradient, flags.z == 3),
// gradient_ps y gradient_clip_ps.
float4 ps_gradient(VsOut s) : SV_Target {
  int px = int(floor(s.position.x));
  int py = int(floor(s.position.y));
  float x = float(px - s.box.x), y = float(py - s.box.y);
  AeGradient g;
  g.rect = to_rect(s.rect);
  g.original = to_rect(s.original);
  g.corners = to_corners(s.radii_x, s.radii_y);
  g.rounded = s.flags.x;
  g.t0 = s.inner.x;
  g.kx = s.inner.y;
  g.ky = s.inner.z;
  g.opacity = s.inner.w;
  g.stops = s.color.x;
  g.count = s.color.y;
  g.degenerate = s.color.z;
  g.clip = to_clip(s.clip);
  return color_of(ae_gradient_shade(g, x, y));
}

// T6.5: glifos A8 (ShapeKind::glyph, flags.z == 2), glyph_ps y glyph_clip_ps.
float4 ps_glyph(VsOut s) : SV_Target {
  int px = int(floor(s.position.x));
  int py = int(floor(s.position.y));
  float x = float(px - s.box.x), y = float(py - s.box.y);
  AeGlyph g;
  g.rect = to_rect(s.rect);
  g.original = to_rect(s.original);
  g.ax = uint(s.inner.x);
  g.ay = uint(s.inner.y);
  g.page = s.flags.x;
  g.b = s.color.x;
  g.g = s.color.y;
  g.r = s.color.z;
  g.a = s.color.w;
  g.clip = to_clip(s.clip);
  return color_of(ae_glyph_shade(g, x, y));
}

float4 ps_shadow(VsOut s) : SV_Target {
  int px = int(floor(s.position.x));
  int py = int(floor(s.position.y));
  float x = float(px - s.box.x), y = float(py - s.box.y);
  AeShadow h;
  h.rect = to_rect(s.rect);
  h.source = to_rect(s.original);
  h.excluded = to_rect(s.inner_original);
  h.sigma = s.inner.x;
  h.b = s.color.x;
  h.g = s.color.y;
  h.r = s.color.z;
  h.a = s.color.w;
  h.clip = to_clip(s.clip);
  h.round = s.flags.x;
  h.tiles = s.flags.y;
  return color_of(ae_shadow_shade(h, x, y));
}

// T6.8: tramos de imagen (ShapeKind::image, flags.z == 5), image_ps e
// image_clip_ps. Ver draw_list.h.
float4 ps_image(VsOut s) : SV_Target {
  int px = int(floor(s.position.x));
  int py = int(floor(s.position.y));
  float x = float(px - s.box.x), y = float(py - s.box.y);
  AeImage m;
  m.shape.rect = to_rect(s.rect);
  m.shape.original = to_rect(s.original);
  m.shape.outer = to_corners(float4(0.0f, 0.0f, 0.0f, 0.0f), float4(0.0f, 0.0f, 0.0f, 0.0f));
  m.shape.outer_rounded = 0u;
  m.shape.inner = ae_rect(0.0f, 0.0f, 0.0f, 0.0f);
  m.shape.inner_original = ae_rect(0.0f, 0.0f, 0.0f, 0.0f);
  m.shape.hole = m.shape.outer;
  m.shape.inner_rounded = 0u;
  m.shape.b = 0u;
  m.shape.g = 0u;
  m.shape.r = 0u;
  m.shape.a = 0u;
  m.shape.clip = to_clip(s.clip);
  m.sx = s.inner_original.x;
  m.sy = s.inner_original.y;
  m.sw = s.inner_original.z;
  m.sh = s.inner_original.w;
  m.ax = uint(s.inner.x);
  m.ay = uint(s.inner.y);
  m.iw = uint(s.inner.z);
  m.ih = uint(s.inner.w);
  m.page = s.flags.x;
  m.opacity = s.inner_radii_x.x;
  m.affine = s.flags.y;
  m.mxx = s.radii_x.x;
  m.myx = s.radii_x.y;
  m.mxy = s.radii_x.z;
  m.myy = s.radii_x.w;
  m.qx = s.radii_y.x;
  m.qy = s.radii_y.y;
  m.gx = uint(s.radii_y.z);
  m.gy = uint(s.radii_y.w);
  m.record = s.inner_radii_y.z != 0.0f ? uint(s.inner_radii_y.x) : 0xFFFFFFFFu;
  m.across = uint(s.inner_radii_y.y);
  return color_of(ae_image_shade(m, x, y));
}
