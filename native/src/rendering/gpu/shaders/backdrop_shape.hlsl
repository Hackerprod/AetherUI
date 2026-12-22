// Última pasada del filtro de fondo (T6.11, ShapeKind::backdrop): amplía el fondo
// desenfocado, le aplica los colores que quedan y sustituye los píxeles de la
// figura según su cobertura. La salida 1 es la cobertura: el dispositivo mezcla
// con ONE / INV_SRC1.
#include "shape.hlsl"
#include "backdrop_pass.hlsli"

struct Replaced {
  float4 color : SV_Target0;
  float4 coverage : SV_Target1;
};

Replaced ps_backdrop(VsOut s) {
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
  a.inner_rounded = 0u;
  a.b = 0u;
  a.g = 0u;
  a.r = 0u;
  a.a = 0u;
  a.clip = to_clip(s.clip);
  AeTexel t = ae_bd_colors(ae_bd_enlarge(bd_input(), bd_target.w, px, py), bd_counts.x);
  AeReplace p = ae_backdrop_shade(a, x, y, t);
  if (p.c == 0u) discard;
  Replaced o;
  o.color = float4(float(p.r), float(p.g), float(p.b), float(p.a)) / 255.0f;
  float c = float(p.c) / 255.0f;
  o.coverage = float4(c, c, c, c);
  return o;
}
