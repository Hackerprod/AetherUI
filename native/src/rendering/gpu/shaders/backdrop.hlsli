// Filtro de fondo en la GPU (T6.11): las cuentas de software/backdrop_filter.h
// escritas por píxel de destino. Compila como HLSL y como C++ (hlsl_compat.h).
// Los valores van en 0..1 y son premultiplicados. Se incluye tras coverage.hlsli.
//
// Quien lo incluye define AeTexel ae_bd_load(int x, int y), el texel de la
// textura de entrada de la pasada; ae_bd_weight(k), el peso k de la gaussiana, y
// ae_bd_color(paso, fila, columna), la matriz de un paso de color
// (filters::ColorStep: filas b, g, r; columnas b, g, r, a).
#ifndef AETHER_BACKDROP_HLSLI
#define AETHER_BACKDROP_HLSLI

// Entrada de una pasada: celda del texel (0, 0) y, si la entrada son píxeles de
// la superficie, su tamaño (se repiten los bordes); 0 si son celdas reducidas.
struct AeSource { int x; int y; int width; int height; };

AE_INLINE AeTexel ae_bd_cell(AeSource s, int x, int y) {
  if (s.width > 0) {
    x = x < 0 ? 0 : x >= s.width ? s.width - 1 : x;
    y = y < 0 ? 0 : y >= s.height ? s.height - 1 : y;
  }
  return ae_bd_load(x - s.x, y - s.y);
}

AE_INLINE AeTexel ae_bd_zero() {
  AeTexel t;
  t.b = 0.0f; t.g = 0.0f; t.r = 0.0f; t.a = 0.0f;
  return t;
}

AE_INLINE AeTexel ae_bd_add(AeTexel t, AeTexel v, float w) {
  t.b = t.b + v.b * w;
  t.g = t.g + v.g * w;
  t.r = t.r + v.r * w;
  t.a = t.a + v.a * w;
  return t;
}

// Mitad de tamaño con [1 3 3 1] / 8 por eje.
AE_INLINE AeTexel ae_bd_halve(AeSource s, int x, int y) {
  AeTexel t = ae_bd_zero();
  AE_LOOP for (int j = 0; j < 4; ++j) {
    float wy = j == 0 || j == 3 ? 0.125f : 0.375f;
    AE_LOOP for (int i = 0; i < 4; ++i) {
      float wx = i == 0 || i == 3 ? 0.125f : 0.375f;
      t = ae_bd_add(t, ae_bd_cell(s, 2 * x - 1 + i, 2 * y - 1 + j), wx * wy);
    }
  }
  return t;
}

// Gaussiana en un eje: (dx, dy) es (1, 0) o (0, 1).
AE_INLINE AeTexel ae_bd_gauss(AeSource s, int radius, int x, int y, int dx, int dy) {
  AeTexel t = ae_bd_add(ae_bd_zero(), ae_bd_cell(s, x, y), ae_bd_weight(0));
  AE_LOOP for (int k = 1; k <= radius; ++k) {
    float w = ae_bd_weight(k);
    t = ae_bd_add(t, ae_bd_cell(s, x - k * dx, y - k * dy), w);
    t = ae_bd_add(t, ae_bd_cell(s, x + k * dx, y + k * dy), w);
  }
  return t;
}

// Píxel (x, y) de la imagen reducida 1 << shift veces, con interpolación
// bilineal entre centros de celda (filters::cell_of y filters::phase_of).
AE_INLINE AeTexel ae_bd_enlarge(AeSource s, int shift, int x, int y) {
  if (shift == 0) return ae_bd_cell(s, x, y);
  int d = 1 << shift;
  int u = 2 * x + 1 - d, v = 2 * y + 1 - d;
  int cx = u >> (shift + 1), cy = v >> (shift + 1);
  float unit = 1.0f / float(2 * d);
  float tx = float(u & (2 * d - 1)) * unit, ty = float(v & (2 * d - 1)) * unit;
  AeTexel t = ae_bd_add(ae_bd_zero(), ae_bd_cell(s, cx, cy), (1.0f - tx) * (1.0f - ty));
  t = ae_bd_add(t, ae_bd_cell(s, cx + 1, cy), tx * (1.0f - ty));
  t = ae_bd_add(t, ae_bd_cell(s, cx, cy + 1), (1.0f - tx) * ty);
  return ae_bd_add(t, ae_bd_cell(s, cx + 1, cy + 1), tx * ty);
}

AE_INLINE float ae_bd_row(int k, int c, AeTexel t) {
  float n = ae_bd_color(k, c, 0) * t.b + ae_bd_color(k, c, 1) * t.g + ae_bd_color(k, c, 2) * t.r + ae_bd_color(k, c, 3) * t.a;
  return clamp(n, 0.0f, t.a);
}

AE_INLINE AeTexel ae_bd_colors(AeTexel t, int count) {
  AE_LOOP for (int k = 0; k < count; ++k) {
    AeTexel n;
    n.b = ae_bd_row(k, 0, t);
    n.g = ae_bd_row(k, 1, t);
    n.r = ae_bd_row(k, 2, t);
    n.a = t.a;
    t = n;
  }
  return t;
}

// Lo que el filtro deja en un píxel: el color filtrado por la cobertura, y la
// cobertura, que es la parte del destino que se sustituye:
// salida + mul(destino, 255 - c), como backdrop::replace.
struct AeReplace { uint b; uint g; uint r; uint a; uint c; };

AE_INLINE AeReplace ae_backdrop_shade(AeShape s, float x, float y, AeTexel t) {
  AeReplace o;
  o.c = ae_unit_byte(ae_shape_coverage(s, x, y));
  o.b = ae_mul(ae_unit_byte(t.b), o.c);
  o.g = ae_mul(ae_unit_byte(t.g), o.c);
  o.r = ae_mul(ae_unit_byte(t.r), o.c);
  o.a = ae_mul(ae_unit_byte(t.a), o.c);
  return o;
}
#endif
