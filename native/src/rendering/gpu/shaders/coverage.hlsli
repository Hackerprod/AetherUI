// Cobertura de figuras del backend GPU (T6.3, T6.4). Fuente única.
//
// Este archivo lo compilan dos compiladores:
//  - fxc / D3DCompile, incluido desde shape.hlsl (pixel shader);
//  - un compilador de C++, incluido desde gpu/emulator.h con hlsl_compat.h.
// Por eso solo usa escalares float y uint, structs, if, for y llamadas: el
// subconjunto común de HLSL y C++. Cualquier cambio aquí cambia a la vez la
// GPU y su emulación en Linux.
//
// Las fórmulas son las del backend de CPU (software/render_kernel.h), en float
// en lugar de double:
//  - área exacta de la intersección de la figura recortada con el píxel cuando
//    el píxel no toca ninguna caja de esquina (`area`, `outside_corners`);
//  - 16 x 16 muestras en el resto (`corners_area`), con el mismo predicado de
//    elipse por esquina (`in_ellipse`, `corner_inside`);
//  - cobertura del trazo y del borde liso = área exterior - área interior;
//  - cuantización a byte con floor(v*255+0.5) y mezcla premultiplicada con
//    mul(a,b) = (a*b+127)/255, la misma aritmética entera que la CPU.
#ifndef AETHER_GPU_COVERAGE_HLSLI
#define AETHER_GPU_COVERAGE_HLSLI

#ifndef AE_LOOP
#define AE_LOOP [loop]
#define AE_BRANCH [branch]
#define AE_INLINE
#endif

struct AeRect { float l; float t; float r; float b; };
// Radios por esquina: 0 arriba izquierda, 1 arriba derecha, 2 abajo derecha,
// 3 abajo izquierda; x horizontal, y vertical.
struct AeCorners { float x0; float x1; float x2; float x3; float y0; float y1; float y2; float y3; };

AE_INLINE AeRect ae_rect(float l, float t, float r, float b) { AeRect o; o.l = l; o.t = t; o.r = r; o.b = b; return o; }

AE_INLINE AeRect ae_intersect(AeRect a, AeRect b) {
  return ae_rect(max(a.l, b.l), max(a.t, b.t), min(a.r, b.r), min(a.b, b.b));
}

AE_INLINE bool ae_empty(AeRect r) { return r.r <= r.l || r.b <= r.t; }

AE_INLINE bool ae_in_ellipse(float dx, float dy, float rx, float ry) {
  if (rx == ry) return dx * dx + dy * dy <= rx * rx;
  return dx * dx * (ry * ry) + dy * dy * (rx * rx) <= (rx * rx) * (ry * ry);
}

AE_INLINE bool ae_corner_inside(AeRect o, AeCorners c, float px, float py) {
  if (px < o.l + c.x0 && py < o.t + c.y0 && !ae_in_ellipse(px - (o.l + c.x0), py - (o.t + c.y0), c.x0, c.y0)) return false;
  if (px > o.r - c.x1 && py < o.t + c.y1 && !ae_in_ellipse(px - (o.r - c.x1), py - (o.t + c.y1), c.x1, c.y1)) return false;
  if (px > o.r - c.x2 && py > o.b - c.y2 && !ae_in_ellipse(px - (o.r - c.x2), py - (o.b - c.y2), c.x2, c.y2)) return false;
  if (px < o.l + c.x3 && py > o.b - c.y3 && !ae_in_ellipse(px - (o.l + c.x3), py - (o.b - c.y3), c.x3, c.y3)) return false;
  return true;
}

AE_INLINE bool ae_outside_corners(AeRect b, AeRect o, AeCorners c) {
  return !(b.l < o.l + c.x0 && b.t < o.t + c.y0) && !(b.r > o.r - c.x1 && b.t < o.t + c.y1) &&
         !(b.r > o.r - c.x2 && b.b > o.b - c.y2) && !(b.l < o.l + c.x3 && b.b > o.b - c.y3);
}

// Área de la figura `original` (con esquinas `c`), recortada a `clipped`,
// dentro del píxel (x, y). `rounded` falso: rectángulo, área exacta.
AE_INLINE float ae_shape_area(AeRect clipped, AeRect original, AeCorners c, bool rounded, float x, float y) {
  AeRect b = ae_intersect(clipped, ae_rect(x, y, x + 1.0f, y + 1.0f));
  if (ae_empty(b)) return 0.0f;
  float whole = (b.r - b.l) * (b.b - b.t);
  if (!rounded) return whole;
  if (ae_outside_corners(b, original, c)) return whole;
  uint inside = 0u;
  float w = b.r - b.l;
  float h = b.b - b.t;
  AE_LOOP for (uint sy = 0u; sy < 16u; ++sy) {
    float py = b.t + (float(sy) + 0.5f) * h / 16.0f;
    AE_LOOP for (uint sx = 0u; sx < 16u; ++sx) {
      float px = b.l + (float(sx) + 0.5f) * w / 16.0f;
      if (ae_corner_inside(original, c, px, py)) inside = inside + 1u;
    }
  }
  return whole * float(inside) / 256.0f;
}

// floor(v*255+0.5) con v acotado a [0,1], como byte() de la CPU.
AE_INLINE uint ae_unit_byte(float v) { return uint(floor(clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f)); }
AE_INLINE uint ae_mul(uint a, uint b) { return (a * b + 127u) / 255u; }

// Figura lista para pintar: la forma exterior y su hueco, cada una con su
// rectángulo recortado, su caja original y sus esquinas. Las coordenadas son
// locales al origen entero de la figura (ShapeInstance::origin), así el float
// guarda las fracciones con toda su precisión aunque la figura esté lejos.
struct AeShape {
  AeRect rect; AeRect original; AeCorners outer; uint outer_rounded;
  AeRect inner; AeRect inner_original; AeCorners hole; uint inner_rounded;
  uint b; uint g; uint r; uint a;
};

// Cobertura sin cuantizar: exterior menos hueco, como el anillo de la CPU.
AE_INLINE float ae_shape_coverage(AeShape s, float x, float y) {
  float outer = ae_shape_area(s.rect, s.original, s.outer, s.outer_rounded != 0u, x, y);
  float hole = ae_shape_area(s.inner, s.inner_original, s.hole, s.inner_rounded != 0u, x, y);
  return outer - hole;
}

// Lo que la figura suma al píxel: canales ya multiplicados por sa y el propio
// sa. El destino queda en src + mul(dst, 255 - sa), que es la mezcla
// ONE / INV_SRC_ALPHA de la GPU con estos valores divididos por 255.
struct AePixel { uint b; uint g; uint r; uint a; };

AE_INLINE AePixel ae_shade(AeShape s, float x, float y) {
  uint sa = ae_mul(s.a, ae_unit_byte(ae_shape_coverage(s, x, y)));
  AePixel p;
  p.b = ae_mul(s.b, sa);
  p.g = ae_mul(s.g, sa);
  p.r = ae_mul(s.r, sa);
  p.a = sa;
  return p;
}

// Composición de una capa con opacidad op (byte), canal a canal, como la CPU:
// lo que la capa suma y el alfa que tapa el destino.
AE_INLINE AePixel ae_layer(uint b, uint g, uint r, uint a, uint op) {
  AePixel p;
  p.b = ae_mul(b, op);
  p.g = ae_mul(g, op);
  p.r = ae_mul(r, op);
  p.a = ae_mul(a, op);
  return p;
}

// Mezcla entera de referencia (la GPU la hace en la unidad de mezcla).
AE_INLINE uint ae_over(uint src, uint dst, uint sa) { return src + ae_mul(dst, 255u - sa); }


// ---- Bordes por lado con esquinas rectas (T6.4, segundo paso) ---------------
//
// Lo mismo que el bucle de muestras de la CPU para un BorderGroup sin radios
// (software/render_kernel.h y software/border_math.h): 16 x 16 muestras por
// píxel recortado; cada una es del lado cuyo cuadrilátero la contiene (arriba,
// derecha, abajo, izquierda, con esa prioridad y solo lados con grosor), pinta
// o no según el estilo del lado y suma color * alfa (con el tono del estilo).
// La cuantización es la de los bordes de la CPU, distinta de la de los
// rellenos: sa = byte(suma_a * área / 256) y cada canal min(sa, byte(...)).
// Los atajos de la CPU (interior de banda) son exactos respecto a este bucle;
// aquí solo se usa el del lado liso, que tampoco cambia el resultado.
//
// Estilos: los valores de AETHER_BORDER_STYLE_*; 0 es lado ausente.
#define AE_DOTTED 2u
#define AE_DASHED 3u
#define AE_SOLID 4u
#define AE_DOUBLE 5u
#define AE_GROOVE 6u
#define AE_RIDGE 7u
#define AE_INSET 8u
#define AE_OUTSET 9u

struct AeBorder {
  AeRect rect;   // caja exterior recortada
  AeRect outer;  // caja exterior
  AeRect inner;  // caja interior
  float t0; float t1; float t2; float t3;  // grosor de cada lado (calculado en double)
  // Color de cada lado sin premultiplicar, en [0, 1], como la CPU.
  float b0; float g0; float r0; float a0;
  float b1; float g1; float r1; float a1;
  float b2; float g2; float r2; float a2;
  float b3; float g3; float r3; float a3;
  uint styles;   // estilo del lado s en los bits 8s..8s+7
};

AE_INLINE float ae_pick(float v0, float v1, float v2, float v3, int s) {
  if (s == 0) return v0;
  if (s == 1) return v1;
  if (s == 2) return v2;
  return v3;
}
AE_INLINE uint ae_border_style(AeBorder g, int s) { return (g.styles >> (8u * uint(s))) & 255u; }
AE_INLINE float ae_thickness(AeBorder g, int s) { return ae_pick(g.t0, g.t1, g.t2, g.t3, s); }

// Vértice k (0 arriba izq., 1 arriba der., 2 abajo der., 3 abajo izq.).
AE_INLINE float ae_vertex_x(AeRect r, int k) { return k == 1 || k == 2 ? r.r : r.l; }
AE_INLINE float ae_vertex_y(AeRect r, int k) { return k >= 2 ? r.b : r.t; }

// border_math::edge: lado izquierdo de a->b (o sobre él).
AE_INLINE bool ae_edge(float ax, float ay, float bx, float by, float x, float y) {
  return (bx - ax) * (y - ay) - (by - ay) * (x - ax) >= 0.0f;
}

// border_math::owner: lado dueño de la muestra o -1.
AE_INLINE int ae_owner(AeBorder g, float x, float y) {
  AE_LOOP for (int s = 0; s < 4; ++s) {
    if (!(ae_thickness(g, s) > 0.0f)) continue;
    int n = (s + 1) % 4;
    float ax = ae_vertex_x(g.outer, s), ay = ae_vertex_y(g.outer, s);
    float bx = ae_vertex_x(g.outer, n), by = ae_vertex_y(g.outer, n);
    float cx = ae_vertex_x(g.inner, n), cy = ae_vertex_y(g.inner, n);
    float dx = ae_vertex_x(g.inner, s), dy = ae_vertex_y(g.inner, s);
    if (ae_edge(ax, ay, bx, by, x, y) && ae_edge(bx, by, cx, cy, x, y) && ae_edge(cx, cy, dx, dy, x, y) && ae_edge(dx, dy, ax, ay, x, y))
      return s;
  }
  return -1;
}

// border_math::depth: distancia desde el borde exterior del lado hacia dentro.
AE_INLINE float ae_depth(AeBorder g, int s, float x, float y) {
  if (s == 0) return y - g.outer.t;
  if (s == 1) return g.outer.r - x;
  if (s == 2) return g.outer.b - y;
  return x - g.outer.l;
}

AE_INLINE float ae_side_length(AeBorder g, int s) { return s % 2 == 0 ? g.outer.r - g.outer.l : g.outer.b - g.outer.t; }
AE_INLINE float ae_along(AeBorder g, int s, float x, float y) { return s % 2 == 0 ? x - g.outer.l : y - g.outer.t; }

// border_math::dot: puntos redondos de diámetro el grosor.
AE_INLINE bool ae_dot(AeBorder g, int s, float x, float y) {
  float t = ae_thickness(g, s), length = ae_side_length(g, s);
  float u = ae_along(g, s, x, y), v = ae_depth(g, s, x, y) - t / 2.0f;
  float c = length / 2.0f;
  if (length > t) {
    float n = max(1.0f, floor((length - t) / (2.0f * t) + 0.5f));
    float q = (length - t) / n;
    c = t / 2.0f + q * clamp(floor((u - t / 2.0f) / q + 0.5f), 0.0f, n);
  }
  float e = u - c;
  return e * e + v * v <= t * t / 4.0f;
}

// border_math::dash: trazos de unos tres grosores repartidos por igual.
AE_INLINE bool ae_dash(AeBorder g, int s, float x, float y) {
  float t = ae_thickness(g, s), length = ae_side_length(g, s);
  float n = max(1.0f, floor(length / (6.0f * t) + 0.5f));
  float period = length / n;
  float phase = ae_along(g, s, x, y) / period;
  return abs(phase - floor(phase + 0.5f)) < 0.25f;
}

// border_math::shade: 0 si la muestra no pinta; si pinta, el factor de r, g y b.
AE_INLINE float ae_shade_side(AeBorder g, int s, uint style, float x, float y) {
  float t = ae_thickness(g, s);
  bool top_left = s == 0 || s == 3;
  if (style == AE_DOTTED) return ae_dot(g, s, x, y) ? 1.0f : 0.0f;
  if (style == AE_DOUBLE) {
    if (!(t >= 3.0f)) return 1.0f;
    float d = ae_depth(g, s, x, y), b = t / 3.0f;
    return d < b || d >= t - b ? 1.0f : 0.0f;
  }
  if (style == AE_GROOVE || style == AE_RIDGE) {
    if (!(t >= 2.0f)) return 1.0f;
    bool dark = style == AE_GROOVE ? top_left : !top_left;
    return (ae_depth(g, s, x, y) < t / 2.0f) == dark ? 0.65f : 1.35f;
  }
  if (style == AE_INSET) return top_left ? 0.65f : 1.35f;
  if (style == AE_OUTSET) return top_left ? 1.35f : 0.65f;
  return 1.0f;
}

// band_side de la CPU: lado cuyo interior de banda contiene el píxel entero.
AE_INLINE int ae_band_side(AeRect o, AeRect hole, float x, float y) {
  float l = x, r = x + 1.0f, t = y, b = y + 1.0f;
  if (l >= hole.l && r <= hole.r) {
    if (t >= o.t && b <= hole.t) return 0;
    if (t >= hole.b && b <= o.b) return 2;
  }
  if (t >= hole.t && b <= hole.b) {
    if (l >= o.l && r <= hole.l) return 3;
    if (l >= hole.r && r <= o.r) return 1;
  }
  return -1;
}

AE_INLINE AePixel ae_border_shade(AeBorder g, float x, float y) {
  AePixel p;
  p.b = 0u; p.g = 0u; p.r = 0u; p.a = 0u;
  AeRect b = ae_intersect(g.rect, ae_rect(x, y, x + 1.0f, y + 1.0f));
  if (ae_empty(b)) return p;
  // Píxel entero dentro de la caja interior: no pinta.
  if (b.l >= g.inner.l && b.r <= g.inner.r && b.t >= g.inner.t && b.b <= g.inner.b) return p;
  float sb = 0.0f, sg = 0.0f, sr = 0.0f, sa = 0.0f;
  float w = b.r - b.l, h = b.b - b.t;
  int band = b.l == x && b.r == x + 1.0f && b.t == y && b.b == y + 1.0f ? ae_band_side(g.outer, g.inner, x, y) : -1;
  uint band_style = band >= 0 ? ae_border_style(g, band) : 0u;
  AE_BRANCH if (band >= 0 && (band_style == 0u || band_style == AE_SOLID)) {
    // Interior de banda de un lado liso o ausente: las 256 muestras son de él.
    if (band_style == 0u) return p;
    float a = ae_pick(g.a0, g.a1, g.a2, g.a3, band);
    sb = 256.0f * (ae_pick(g.b0, g.b1, g.b2, g.b3, band) * a);
    sg = 256.0f * (ae_pick(g.g0, g.g1, g.g2, g.g3, band) * a);
    sr = 256.0f * (ae_pick(g.r0, g.r1, g.r2, g.r3, band) * a);
    sa = 256.0f * a;
  } else {
    AE_LOOP for (uint iy = 0u; iy < 16u; ++iy) {
      float py = b.t + (float(iy) + 0.5f) * h / 16.0f;
      AE_LOOP for (uint ix = 0u; ix < 16u; ++ix) {
        float px = b.l + (float(ix) + 0.5f) * w / 16.0f;
        // En el interior de banda todas las muestras son del lado `band`.
        int side = band;
        if (side < 0) {
          if (px >= g.inner.l && px <= g.inner.r && py >= g.inner.t && py <= g.inner.b) continue;
          side = ae_owner(g, px, py);
          if (side < 0) continue;
        }
        uint style = ae_border_style(g, side);
        if (style == 0u) continue;
        if (style == AE_DASHED && !ae_dash(g, side, px, py)) continue;
        float a = ae_pick(g.a0, g.a1, g.a2, g.a3, side);
        float cb = ae_pick(g.b0, g.b1, g.b2, g.b3, side);
        float cg = ae_pick(g.g0, g.g1, g.g2, g.g3, side);
        float cr = ae_pick(g.r0, g.r1, g.r2, g.r3, side);
        if (style != AE_SOLID && style != AE_DASHED) {
          float f = ae_shade_side(g, side, style, px, py);
          if (!(f > 0.0f)) continue;
          cb = clamp(cb * f, 0.0f, 1.0f);
          cg = clamp(cg * f, 0.0f, 1.0f);
          cr = clamp(cr * f, 0.0f, 1.0f);
        }
        sb = sb + cb * a;
        sg = sg + cg * a;
        sr = sr + cr * a;
        sa = sa + a;
      }
    }
  }
  float scale = w * h / 256.0f;
  p.a = ae_unit_byte(sa * scale);
  p.b = min(p.a, ae_unit_byte(sb * scale));
  p.g = min(p.a, ae_unit_byte(sg * scale));
  p.r = min(p.a, ae_unit_byte(sr * scale));
  return p;
}

#endif
