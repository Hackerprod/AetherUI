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
#ifndef AE_UNROLL
#ifdef __cplusplus
#define AE_UNROLL
#else
#define AE_UNROLL [unroll]
#endif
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

// ¿La esquina k (0 arriba izq., 1 arriba der., 2 abajo der., 3 abajo izq.)
// deja fuera la muestra? Es la prueba de ae_corner_inside para una esquina.
AE_INLINE bool ae_corner_cut(AeRect o, AeCorners c, uint k, float px, float py) {
  if (k == 0u) return px < o.l + c.x0 && py < o.t + c.y0 && !ae_in_ellipse(px - (o.l + c.x0), py - (o.t + c.y0), c.x0, c.y0);
  if (k == 1u) return px > o.r - c.x1 && py < o.t + c.y1 && !ae_in_ellipse(px - (o.r - c.x1), py - (o.t + c.y1), c.x1, c.y1);
  if (k == 2u) return px > o.r - c.x2 && py > o.b - c.y2 && !ae_in_ellipse(px - (o.r - c.x2), py - (o.b - c.y2), c.x2, c.y2);
  return px < o.l + c.x3 && py > o.b - c.y3 && !ae_in_ellipse(px - (o.l + c.x3), py - (o.b - c.y3), c.x3, c.y3);
}

AE_INLINE float ae_sample_at(float lo, float size, uint s) { return lo + (float(s) + 0.5f) * size / 16.0f; }

// Primera muestra s (0..16) con ae_sample_at(lo, size, s) >= x, calculada
// sin la prueba exacta: solo es el punto de partida de una corrección, así
// que un error de redondeo o un valor no finito no cambian el resultado.
AE_INLINE uint ae_guess(float lo, float size, float x) {
  float g = ceil((x - lo) * 16.0f / size - 0.5f);
  if (!(g > 0.0f)) return 0u;  // también NaN
  return g >= 16.0f ? 16u : uint(g);
}

// Media anchura de la elipse (rx, ry) a distancia vertical d de su centro.
AE_INLINE float ae_half_width(float d, float rx, float ry) {
  float t = d / ry;
  return rx * sqrt(max(0.0f, 1.0f - t * t));
}

// Dónde empieza en la fila py lo que no cortan las esquinas izquierdas, y
// dónde acaba lo que no cortan las derechas (aproximado, para ae_guess).
AE_INLINE float ae_corners_left(AeRect o, AeCorners c, float py) {
  float x = -3.0e38f;
  if (c.x0 > 0.0f && c.y0 > 0.0f && py < o.t + c.y0) x = max(x, o.l + c.x0 - ae_half_width(o.t + c.y0 - py, c.x0, c.y0));
  if (c.x3 > 0.0f && c.y3 > 0.0f && py > o.b - c.y3) x = max(x, o.l + c.x3 - ae_half_width(py - (o.b - c.y3), c.x3, c.y3));
  return x;
}
AE_INLINE float ae_corners_right(AeRect o, AeCorners c, float py) {
  float x = 3.0e38f;
  if (c.x1 > 0.0f && c.y1 > 0.0f && py < o.t + c.y1) x = min(x, o.r - c.x1 + ae_half_width(o.t + c.y1 - py, c.x1, c.y1));
  if (c.x2 > 0.0f && c.y2 > 0.0f && py > o.b - c.y2) x = min(x, o.r - c.x2 + ae_half_width(py - (o.b - c.y2), c.x2, c.y2));
  return x;
}
AE_INLINE bool ae_corners_keep_left(AeRect o, AeCorners c, float px, float py) {
  return !ae_corner_cut(o, c, 0u, px, py) && !ae_corner_cut(o, c, 3u, px, py);
}
AE_INLINE bool ae_corners_keep_right(AeRect o, AeCorners c, float px, float py) {
  return !ae_corner_cut(o, c, 1u, px, py) && !ae_corner_cut(o, c, 2u, px, py);
}

// Cuántas de las 16x16 muestras del píxel b caen dentro de las esquinas: el
// mismo número que el bucle de 256 pruebas, sin hacerlas. Como en
// corners_area de la CPU (T4.4): las coordenadas de las muestras crecen con
// el índice y, dentro de la caja de la esquina k, la prueba de la elipse
// crece al acercarse al vértice. Así (a) si la muestra extrema más cercana a
// cada vértice no queda cortada, están todas dentro; (b) si la más lejana de
// algún vértice queda cortada, están todas fuera. Si no, en cada fila las
// muestras cortadas por las esquinas izquierdas son un prefijo y por las
// derechas un sufijo: dos búsquedas binarias dan el tramo de dentro.
AE_INLINE uint ae_corner_count(AeRect b, AeRect o, AeCorners c) {
  float w = b.r - b.l, h = b.b - b.t;
  float x0 = ae_sample_at(b.l, w, 0u), x1 = ae_sample_at(b.l, w, 15u);
  float y0 = ae_sample_at(b.t, h, 0u), y1 = ae_sample_at(b.t, h, 15u);
  if (ae_corner_cut(o, c, 0u, x1, y1) || ae_corner_cut(o, c, 1u, x0, y1) || ae_corner_cut(o, c, 2u, x0, y0) || ae_corner_cut(o, c, 3u, x1, y0))
    return 0u;
  if (!ae_corner_cut(o, c, 0u, x0, y0) && !ae_corner_cut(o, c, 1u, x1, y0) && !ae_corner_cut(o, c, 2u, x1, y1) && !ae_corner_cut(o, c, 3u, x0, y1))
    return 256u;
  uint inside = 0u;
  AE_LOOP for (uint sy = 0u; sy < 16u; ++sy) {
    float py = ae_sample_at(b.t, h, sy);
    // a: primera muestra que no cortan las esquinas izquierdas (0 y 3); se
    // parte de la columna del arco y se corrige con la prueba exacta.
    uint a = ae_guess(b.l, w, ae_corners_left(o, c, py));
    AE_LOOP while (a > 0u && ae_corners_keep_left(o, c, ae_sample_at(b.l, w, a - 1u), py)) a = a - 1u;
    AE_LOOP while (a < 16u && !ae_corners_keep_left(o, c, ae_sample_at(b.l, w, a), py)) a = a + 1u;
    // e: primera muestra desde a que cortan las esquinas derechas (1 y 2).
    uint e = max(a, ae_guess(b.l, w, ae_corners_right(o, c, py)));
    AE_LOOP while (e > a && !ae_corners_keep_right(o, c, ae_sample_at(b.l, w, e - 1u), py)) e = e - 1u;
    AE_LOOP while (e < 16u && ae_corners_keep_right(o, c, ae_sample_at(b.l, w, e), py)) e = e + 1u;
    inside = inside + (e - a);
  }
  return inside;
}

// Área de la figura `original` (con esquinas `c`), recortada a `clipped`,
// dentro del píxel (x, y). `rounded` falso: rectángulo, área exacta.
AE_INLINE float ae_shape_area(AeRect clipped, AeRect original, AeCorners c, bool rounded, float x, float y) {
  AeRect b = ae_intersect(clipped, ae_rect(x, y, x + 1.0f, y + 1.0f));
  if (ae_empty(b)) return 0.0f;
  float whole = (b.r - b.l) * (b.b - b.t);
  if (!rounded) return whole;
  if (ae_outside_corners(b, original, c)) return whole;
  return whole * float(ae_corner_count(b, original, c)) / 256.0f;
}

// floor(v*255+0.5) con v acotado a [0,1], como byte() de la CPU.
AE_INLINE uint ae_unit_byte(float v) { return uint(floor(clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f)); }
AE_INLINE uint ae_mul(uint a, uint b) { return (a * b + 127u) / 255u; }

// Figura lista para pintar: la forma exterior y su hueco, cada una con su
// rectángulo recortado, su caja original y sus esquinas. Las coordenadas son
// locales al origen entero de la figura (ShapeInstance::origin), así el float
// guarda las fracciones con toda su precisión aunque la figura esté lejos.
// T6.9: recortes redondeados activos de una figura, como la cadena de
// CurvedClip de la CPU (render_kernel.h): count curvas desde el float record
// de DrawList::data (4 texels cada una: l, t, r, b relativos al origen entero
// del registro, radio uniforme, 1 si va por esquinas, 2 sin uso, radios x,
// radios y, 2 sin uso). ox, oy: ese origen menos el de la figura, enteros.
// AE_CLIP_MODE 0 quita el código (pixel shaders sin recorte redondeado).
#ifndef AE_CLIP_MODE
#define AE_CLIP_MODE 0
#endif
struct AeClip { uint record; uint count; float ox; float oy; };

struct AeShape {
  AeRect rect; AeRect original; AeCorners outer; uint outer_rounded;
  AeRect inner; AeRect inner_original; AeCorners hole; uint inner_rounded;
  uint b; uint g; uint r; uint a;
  AeClip clip;
};

#if AE_CLIP_MODE != 0
// contains de la CPU: dentro de la caja (bordes incluidos) y, con radio r,
// a menos de r del rectángulo encogido r.
AE_INLINE bool ae_contains(AeRect o, float r, float x, float y) {
  if (ae_empty(o) || x < o.l || x > o.r || y < o.t || y > o.b) return false;
  if (r == 0.0f) return true;
  float dx = x - clamp(x, o.l + r, o.r - r), dy = y - clamp(y, o.t + r, o.b - r);
  return dx * dx + dy * dy <= r * r;
}

AE_INLINE AeRect ae_clip_box(AeClip c, uint i) {
  return ae_rect(ae_data(i) + c.ox, ae_data(i + 1u) + c.oy, ae_data(i + 2u) + c.ox, ae_data(i + 3u) + c.oy);
}

AE_INLINE AeCorners ae_clip_corners(uint i) {
  AeCorners k;
  k.x0 = ae_data(i + 8u); k.x1 = ae_data(i + 9u); k.x2 = ae_data(i + 10u); k.x3 = ae_data(i + 11u);
  k.y0 = ae_data(i + 12u); k.y1 = ae_data(i + 13u); k.y2 = ae_data(i + 14u); k.y3 = ae_data(i + 15u);
  return k;
}

// clip_contains: la muestra está dentro de todas las curvas.
AE_INLINE bool ae_clip_contains(AeClip c, float x, float y) {
  AE_LOOP for (uint k = 0u; k < c.count; ++k) {
    uint i = c.record + 16u * k;
    AeRect o = ae_clip_box(c, i);
    if (ae_data(i + 5u) == 0.0f) {
      if (!ae_contains(o, ae_data(i + 4u), x, y)) return false;
    } else if (!(ae_contains(o, 0.0f, x, y) && ae_corner_inside(o, ae_clip_corners(i), x, y))) {
      return false;
    }
  }
  return true;
}

// central: el píxel recortado b queda entero fuera de las esquinas de todas
// las curvas (todas sus muestras están dentro del recorte).
AE_INLINE bool ae_clip_central(AeClip c, AeRect b) {
  AE_LOOP for (uint k = 0u; k < c.count; ++k) {
    uint i = c.record + 16u * k;
    AeRect o = ae_clip_box(c, i);
    if (ae_data(i + 5u) != 0.0f) {
      if (!ae_outside_corners(b, o, ae_clip_corners(i))) return false;
    } else {
      float r = ae_data(i + 4u);
      if (!((b.l >= o.l + r && b.r <= o.r - r) || (b.t >= o.t + r && b.b <= o.b - r))) return false;
    }
  }
  return true;
}

// joint_area de la CPU: 16×16 muestras dentro de la figura, fuera del hueco
// y dentro del recorte.
AE_INLINE float ae_joint_area(AeShape s, AeRect b) {
  uint inside = 0u;
  float w = b.r - b.l, h = b.b - b.t;
  AE_LOOP for (uint sy = 0u; sy < 16u; ++sy) {
    float py = b.t + (float(sy) + 0.5f) * h / 16.0f;
    AE_LOOP for (uint sx = 0u; sx < 16u; ++sx) {
      float px = b.l + (float(sx) + 0.5f) * w / 16.0f;
      bool shape = ae_contains(s.original, 0.0f, px, py) && (s.outer_rounded == 0u || ae_corner_inside(s.original, s.outer, px, py));
      bool hole = ae_contains(s.inner_original, 0.0f, px, py) && (s.inner_rounded == 0u || ae_corner_inside(s.inner_original, s.hole, px, py));
      if (shape && !hole && ae_clip_contains(s.clip, px, py)) inside = inside + 1u;
    }
  }
  return w * h * float(inside) / 256.0f;
}
#endif

// Cobertura sin cuantizar: exterior menos hueco, como el anillo de la CPU.
AE_INLINE float ae_shape_coverage(AeShape s, float x, float y) {
#if AE_CLIP_MODE != 0
  // Con recorte redondeado, un píxel que no le es central se muestrea entero.
  AE_BRANCH if (s.clip.count > 0u) {
    AeRect b = ae_intersect(s.rect, ae_rect(x, y, x + 1.0f, y + 1.0f));
    if (ae_empty(b)) return 0.0f;
    if (!ae_clip_central(s.clip, b)) return ae_joint_area(s, b);
  }
#endif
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

// ---- Glifos A8 (T6.5) ----------------------------------------------------------
//
// La rama de máscara de la CPU (render_kernel.h, draw.mask) en su ruta
// general: el byte de la máscara en el píxel, filtrado por el área del píxel
// dentro del recorte rectangular (filtered_a8, la identidad en un píxel
// entero), bajo recorte redondeado multiplicado por las muestras de la
// rejilla 16x16 que caen dentro ((mask * dentro + 128) / 256), y luego
// sa = mul(alfa, mask) y los canales mul(canal, sa), como un relleno.
// Quien incluye este archivo define AE_ATLAS y ae_atlas(página, x, y), el
// byte de la máscara en el texel (x, y) de esa página del atlas.
#ifdef AE_ATLAS
struct AeGlyph {
  AeRect rect; AeRect original;  // recortado y caja entera de la máscara
  uint ax; uint ay; uint page;   // texel de la esquina de la máscara en el atlas
  uint b; uint g; uint r; uint a;
  AeClip clip;
};

AE_INLINE AePixel ae_glyph_shade(AeGlyph s, float x, float y) {
  AePixel p;
  p.b = 0u; p.g = 0u; p.r = 0u; p.a = 0u;
  AeRect b = ae_intersect(s.rect, ae_rect(x, y, x + 1.0f, y + 1.0f));
  if (ae_empty(b)) return p;
  uint mask = ae_atlas(s.page, s.ax + uint(x - s.original.l), s.ay + uint(y - s.original.t));
  float area = clamp((b.r - b.l) * (b.b - b.t), 0.0f, 1.0f);
  mask = uint(clamp(floor(float(mask) * area + 0.5f), 0.0f, 255.0f));
#if AE_CLIP_MODE != 0
  AE_BRANCH if (s.clip.count > 0u && mask != 0u) {
    if (!ae_clip_central(s.clip, b)) {
      uint inside = 0u;
      float w = b.r - b.l, h = b.b - b.t;
      AE_LOOP for (uint sy = 0u; sy < 16u; ++sy) {
        float py = b.t + (float(sy) + 0.5f) * h / 16.0f;
        AE_LOOP for (uint sx = 0u; sx < 16u; ++sx) {
          float px = b.l + (float(sx) + 0.5f) * w / 16.0f;
          if (ae_clip_contains(s.clip, px, py)) inside = inside + 1u;
        }
      }
      mask = (mask * inside + 128u) / 256u;
    }
  }
#endif
  uint sa = ae_mul(s.a, mask);
  p.b = ae_mul(s.b, sa);
  p.g = ae_mul(s.g, sa);
  p.r = ae_mul(s.r, sa);
  p.a = sa;
  return p;
}
#endif

// ---- Degradados lineales (T6.6) ---------------------------------------------
//
// La rama de degradado de la CPU (render_kernel.h): un píxel "interior" (entero
// dentro del relleno recortado, central o con su caja entera dentro de la
// figura y del recorte, y sin parada dentro de su rango de t) toma una muestra
// en su centro; el resto suma las 16x16 muestras que caen dentro de la figura
// y del recorte y las escala por el área del píxel recortado. Cada muestra es
// gradient_sample: la última parada con offset <= t y la siguiente,
// interpoladas en premultiplicado y multiplicadas por la opacidad. Después
// sa = byte(alfa) y cada canal min(sa, byte(canal)), como la CPU.
struct AeGradient {
  AeRect rect; AeRect original; AeCorners corners; uint rounded;
  float t0; float kx; float ky; float opacity;
  uint stops; uint count; uint degenerate;
  AeClip clip;
};

AE_INLINE float ae_gradient_t(AeGradient g, float x, float y) { return g.t0 + x * g.kx + y * g.ky; }
AE_INLINE float ae_stop_offset(AeGradient g, uint i) { return ae_data(g.stops + i); }

// upper_bound de la CPU: cuántas paradas tienen offset <= t, buscando desde
// `from` (las muestras de un píxel caen casi siempre en el mismo tramo).
AE_INLINE uint ae_stop_index(AeGradient g, float t, uint from) {
  uint i = from;
  AE_LOOP while (i > 0u && t < ae_stop_offset(g, i - 1u)) i = i - 1u;
  AE_LOOP while (i < g.count && !(t < ae_stop_offset(g, i))) i = i + 1u;
  return i;
}

struct AeColor { float b; float g; float r; float a; };

AE_INLINE AeColor ae_stop_color(AeGradient g, uint k) {
  uint i = g.stops + (g.count + 3u) / 4u * 4u + 4u * k;
  AeColor c;
  c.b = ae_data(i); c.g = ae_data(i + 1u); c.r = ae_data(i + 2u); c.a = ae_data(i + 3u);
  return c;
}

// Tramo de gradient_sample en (x, y): cuántas paradas tienen offset <= t.
AE_INLINE uint ae_gradient_index(AeGradient g, float t, uint hint) {
  // Longitud cero: la CPU divide por cero; t = -inf da la primera parada y
  // +inf o NaN la última.
  if (g.degenerate != 0u) return t < 0.0f ? 0u : g.count;
  return ae_stop_index(g, t, hint);
}

// gradient_sample con su t y su tramo i.
AE_INLINE AeColor ae_gradient_color(AeGradient g, float t, uint i) {
  AeColor a = ae_stop_color(g, i == 0u ? 0u : i - 1u);
  AeColor c = a;
  if (i > 0u && i < g.count) {
    AeColor b = ae_stop_color(g, i);
    float lo = ae_stop_offset(g, i - 1u);
    float u = (t - lo) / (ae_stop_offset(g, i) - lo);
    c.b = a.b + (b.b - a.b) * u;
    c.g = a.g + (b.g - a.g) * u;
    c.r = a.r + (b.r - a.r) * u;
    c.a = a.a + (b.a - a.a) * u;
  }
  c.b = c.b * g.opacity; c.g = c.g * g.opacity; c.r = c.r * g.opacity; c.a = c.a * g.opacity;
  return c;
}

AE_INLINE bool ae_in_gradient_shape(AeGradient g, float x, float y) {
  return g.rounded == 0u || ae_corner_inside(g.original, g.corners, x, y);
}

// gradient_pixel_interior de la CPU para el píxel entero (x, y).
AE_INLINE bool ae_gradient_interior(AeGradient g, float x, float y) {
  if (x < g.rect.l || x + 1.0f > g.rect.r || y < g.rect.t || y + 1.0f > g.rect.b) return false;
  AeRect b = ae_rect(x, y, x + 1.0f, y + 1.0f);
  // Figura: central (fuera de las cajas de esquina) o caja entera dentro.
  if (g.rounded != 0u && !ae_outside_corners(b, g.original, g.corners) &&
      !(ae_in_gradient_shape(g, b.l, b.t) && ae_in_gradient_shape(g, b.r, b.t) && ae_in_gradient_shape(g, b.r, b.b) &&
        ae_in_gradient_shape(g, b.l, b.b)))
    return false;
#if AE_CLIP_MODE != 0
  if (g.clip.count > 0u && !ae_clip_central(g.clip, b) &&
      !(ae_clip_contains(g.clip, b.l, b.t) && ae_clip_contains(g.clip, b.r, b.t) && ae_clip_contains(g.clip, b.r, b.b) &&
        ae_clip_contains(g.clip, b.l, b.b)))
    return false;
#endif
  if (g.degenerate != 0u) return false;
  // Rango de t en el píxel: t es afín, sus extremos están en dos esquinas.
  float tmin = ae_gradient_t(g, g.kx >= 0.0f ? x : x + 1.0f, g.ky >= 0.0f ? y : y + 1.0f);
  float tmax = ae_gradient_t(g, g.kx >= 0.0f ? x + 1.0f : x, g.ky >= 0.0f ? y + 1.0f : y);
  AE_LOOP for (uint k = 0u; k < g.count; ++k) {
    float o = ae_stop_offset(g, k);
    if (o > tmin && o < tmax) return false;
  }
  return true;
}

// ---- Degradado por filas (T6.7, rendimiento) ---------------------------------
//
// En un píxel que no es interior, las 16x16 muestras se suman fila a fila sin
// probarlas una a una. En una fila, las muestras dentro de la figura y de
// cada curva del recorte forman un tramo: cada prueba se parte en una
// mitad izquierda que solo puede pasar de falso a verdadero al avanzar y una
// derecha que solo puede pasar de verdadero a falso (las mismas operaciones
// en float que ae_clip_contains y ae_corner_inside, que son monótonas). Los
// extremos del tramo se estiman con la raíz del arco más restrictivo y se
// corrigen con las pruebas exactas (casi siempre una o dos), así que el tramo
// es exacto: el mismo conjunto de muestras que el bucle. Dentro del tramo t crece o decrece con la columna:
// las muestras de cada tramo de paradas son contiguas, y su suma es la de
// una función lineal de t (n·a + (b-a)·Σu). Diferencia con el bucle: la
// suma de t se hace con la serie aritmética, no muestra a muestra, así que
// puede cambiar el último bit del float.

#if AE_CLIP_MODE != 0
struct AeCurve { AeRect o; float r; uint elliptic; uint rec; };  // radios por esquina en rec, con ae_clip_corners

AE_INLINE AeCurve ae_load_curve(AeClip c, uint k) {
  uint i = c.record + 16u * k;
  AeCurve v;
  v.o = ae_clip_box(c, i);
  v.r = ae_data(i + 4u);
  v.elliptic = ae_data(i + 5u) != 0.0f ? 1u : 0u;
  v.rec = i;
  return v;
}

// La fila py puede tener alguna muestra dentro de la curva.
AE_INLINE bool ae_curve_row(AeCurve v, float py) {
  if (ae_empty(v.o) || py < v.o.t || py > v.o.b) return false;
  if (v.elliptic != 0u || v.r == 0.0f) return true;
  float dy = py - clamp(py, v.o.t + v.r, v.o.b - v.r);
  return dy * dy <= v.r * v.r;  // con dx = 0, el mejor caso de la fila
}

// Mitad izquierda de la prueba de la curva: verdadera desde un punto de la
// fila en adelante.
AE_INLINE bool ae_curve_left(AeCurve v, float px, float py) {
  if (px < v.o.l) return false;
  if (v.elliptic != 0u) {
    AeCorners q = ae_clip_corners(v.rec);
    return !(px < v.o.l + q.x0 && py < v.o.t + q.y0 && !ae_in_ellipse(px - (v.o.l + q.x0), py - (v.o.t + q.y0), q.x0, q.y0)) &&
           !(px < v.o.l + q.x3 && py > v.o.b - q.y3 && !ae_in_ellipse(px - (v.o.l + q.x3), py - (v.o.b - q.y3), q.x3, q.y3));
  }
  if (v.r == 0.0f) return true;
  float dx = px - clamp(px, v.o.l + v.r, v.o.r - v.r), dy = py - clamp(py, v.o.t + v.r, v.o.b - v.r);
  return dx >= 0.0f || dx * dx + dy * dy <= v.r * v.r;
}

// Mitad derecha: verdadera hasta un punto de la fila.
AE_INLINE bool ae_curve_right(AeCurve v, float px, float py) {
  if (px > v.o.r) return false;
  if (v.elliptic != 0u) {
    AeCorners q = ae_clip_corners(v.rec);
    return !(px > v.o.r - q.x1 && py < v.o.t + q.y1 && !ae_in_ellipse(px - (v.o.r - q.x1), py - (v.o.t + q.y1), q.x1, q.y1)) &&
           !(px > v.o.r - q.x2 && py > v.o.b - q.y2 && !ae_in_ellipse(px - (v.o.r - q.x2), py - (v.o.b - q.y2), q.x2, q.y2));
  }
  if (v.r == 0.0f) return true;
  float dx = px - clamp(px, v.o.l + v.r, v.o.r - v.r), dy = py - clamp(py, v.o.t + v.r, v.o.b - v.r);
  return dx <= 0.0f || dx * dx + dy * dy <= v.r * v.r;
}

// Columnas aproximadas donde empiezan y acaban las mitades de la curva en la
// fila py (para ae_guess; la prueba exacta corrige).
AE_INLINE float ae_curve_left_x(AeCurve v, float py) {
  if (v.elliptic != 0u) return max(v.o.l, ae_corners_left(v.o, ae_clip_corners(v.rec), py));
  if (v.r == 0.0f) return v.o.l;
  float dy = py - clamp(py, v.o.t + v.r, v.o.b - v.r);
  return max(v.o.l, v.o.l + v.r - sqrt(max(0.0f, v.r * v.r - dy * dy)));
}
AE_INLINE float ae_curve_right_x(AeCurve v, float py) {
  if (v.elliptic != 0u) return min(v.o.r, ae_corners_right(v.o, ae_clip_corners(v.rec), py));
  if (v.r == 0.0f) return v.o.r;
  float dy = py - clamp(py, v.o.t + v.r, v.o.b - v.r);
  return min(v.o.r, v.o.r - v.r + sqrt(max(0.0f, v.r * v.r - dy * dy)));
}
#endif

// Suma de gradient_sample (sin la opacidad) en las muestras s de [s0, s1) de
// la fila, todas en el tramo de paradas i, con t de la primera y la última.
AE_INLINE AeColor ae_ramp_sum(AeGradient g, uint i, float n, float tfirst, float tlast) {
  AeColor a = ae_stop_color(g, i == 0u ? 0u : i - 1u);
  AeColor c;
  c.b = a.b * n; c.g = a.g * n; c.r = a.r * n; c.a = a.a * n;
  if (i > 0u && i < g.count) {
    AeColor e = ae_stop_color(g, i);
    float lo = ae_stop_offset(g, i - 1u);
    float su = (n * (tfirst + tlast) * 0.5f - n * lo) / (ae_stop_offset(g, i) - lo);
    c.b += (e.b - a.b) * su;
    c.g += (e.g - a.g) * su;
    c.r += (e.r - a.r) * su;
    c.a += (e.a - a.a) * su;
  }
  return c;
}

// Mitades izquierda y derecha de la prueba de una muestra del degradado: la
// figura y cada curva del recorte (cargadas cuando hacen falta; la caché de
// texturas sirve las repeticiones).
AE_INLINE bool ae_rows_left(AeGradient g, float px, float py) {
  if (g.rounded != 0u && !ae_corners_keep_left(g.original, g.corners, px, py)) return false;
#if AE_CLIP_MODE != 0
  AE_LOOP for (uint k = 0u; k < g.clip.count; ++k)
    if (!ae_curve_left(ae_load_curve(g.clip, k), px, py)) return false;
#endif
  return true;
}
AE_INLINE bool ae_rows_right(AeGradient g, float px, float py) {
  if (g.rounded != 0u && !ae_corners_keep_right(g.original, g.corners, px, py)) return false;
#if AE_CLIP_MODE != 0
  AE_LOOP for (uint k = 0u; k < g.clip.count; ++k)
    if (!ae_curve_right(ae_load_curve(g.clip, k), px, py)) return false;
#endif
  return true;
}

AE_INLINE AeColor ae_gradient_rows(AeGradient g, AeRect b) {
  AeColor sum;
  sum.b = 0.0f; sum.g = 0.0f; sum.r = 0.0f; sum.a = 0.0f;
  float w = b.r - b.l, h = b.b - b.t;
  AE_LOOP for (uint sy = 0u; sy < 16u; ++sy) {
    float py = ae_sample_at(b.t, h, sy);
    // Columnas aproximadas de los arcos más restrictivos de la fila, y si la
    // fila tiene algo dentro de cada curva.
    float xl = g.rounded != 0u ? ae_corners_left(g.original, g.corners, py) : -3.0e38f;
    float xr = g.rounded != 0u ? ae_corners_right(g.original, g.corners, py) : 3.0e38f;
    bool row = true;
#if AE_CLIP_MODE != 0
    AE_LOOP for (uint k = 0u; k < g.clip.count; ++k) {
      AeCurve v = ae_load_curve(g.clip, k);
      if (!ae_curve_row(v, py)) row = false;
      xl = max(xl, ae_curve_left_x(v, py));
      xr = min(xr, ae_curve_right_x(v, py));
    }
#endif
    if (!row) continue;
    // a: primera muestra que pasa todas las mitades izquierdas; e: primera
    // desde a que falla alguna derecha. Se parte de las columnas aproximadas
    // y se corrige con las pruebas exactas, que son monótonas.
    uint a = ae_guess(b.l, w, xl);
    AE_LOOP while (a > 0u) {
      if (!ae_rows_left(g, ae_sample_at(b.l, w, a - 1u), py)) break;
      a = a - 1u;
    }
    AE_LOOP while (a < 16u) {
      if (ae_rows_left(g, ae_sample_at(b.l, w, a), py)) break;
      a = a + 1u;
    }
    uint e = max(a, ae_guess(b.l, w, xr));
    AE_LOOP while (e > a) {
      if (ae_rows_right(g, ae_sample_at(b.l, w, e - 1u), py)) break;
      e = e - 1u;
    }
    AE_LOOP while (e < 16u) {
      if (!ae_rows_right(g, ae_sample_at(b.l, w, e), py)) break;
      e = e + 1u;
    }
    // Tramos de paradas a lo largo de [a, e): el índice es monótono en s.
    uint s0 = a;
    AE_LOOP while (s0 < e) {
      float t0 = ae_gradient_t(g, ae_sample_at(b.l, w, s0), py);
      uint seg = ae_gradient_index(g, t0, 0u);
      // s1: primera muestra de [s0+1, e) con otro tramo.
      uint l2 = s0 + 1u, h2 = e;
      AE_LOOP for (uint m = 0u; m < 5u && l2 < h2; ++m) {
        uint mid = (l2 + h2) / 2u;
        if (ae_gradient_index(g, ae_gradient_t(g, ae_sample_at(b.l, w, mid), py), seg) == seg) l2 = mid + 1u;
        else h2 = mid;
      }
      uint s1 = l2;
      float t1 = ae_gradient_t(g, ae_sample_at(b.l, w, s1 - 1u), py);
      AeColor c = ae_ramp_sum(g, seg, float(s1 - s0), t0, t1);
      sum.b += c.b; sum.g += c.g; sum.r += c.r; sum.a += c.a;
      s0 = s1;
    }
  }
  sum.b *= g.opacity; sum.g *= g.opacity; sum.r *= g.opacity; sum.a *= g.opacity;
  return sum;
}

AE_INLINE AePixel ae_gradient_shade(AeGradient g, float x, float y) {
  AePixel p;
  p.b = 0u; p.g = 0u; p.r = 0u; p.a = 0u;
  AeRect b = ae_intersect(g.rect, ae_rect(x, y, x + 1.0f, y + 1.0f));
  if (ae_empty(b)) return p;
  AeColor sum;
  AE_BRANCH if (ae_gradient_interior(g, x, y)) {
    float t = ae_gradient_t(g, x + 0.5f, y + 0.5f);
    sum = ae_gradient_color(g, t, ae_gradient_index(g, t, 0u));
  } else {
    sum.b = 0.0f; sum.g = 0.0f; sum.r = 0.0f; sum.a = 0.0f;
    float w = b.r - b.l, h = b.b - b.t;
    sum = ae_gradient_rows(g, b);
    float scale = w * h / 256.0f;
    sum.b *= scale; sum.g *= scale; sum.r *= scale; sum.a *= scale;
  }
  p.a = ae_unit_byte(sum.a);
  p.b = min(p.a, ae_unit_byte(sum.b));
  p.g = min(p.a, ae_unit_byte(sum.g));
  p.r = min(p.a, ae_unit_byte(sum.r));
  return p;
}

// ---- Sombras exteriores rectangulares (T6.7) ----------------------------------
//
// La rama de sombra de la CPU (render_kernel.h, draw.shadow): la figura es la
// caja source con desenfoque gaussiano sigma, separable; en un eje la integral
// en [lo, hi] de Phi((t-a)/sigma) - Phi((t-b)/sigma), y la cobertura del
// píxel es total menos la parte bajo la caja excluida (la del propio
// elemento): col*fila - col_exc*fila_exc. La CPU integra con Gauss-Legendre de
// 16 nodos; aquí se usa la primitiva exacta, sigma*(G(u_hi) - G(u_lo)) con
// G(u) = u*Phi(u) + phi(u), y erfc de Abramowitz-Stegun 7.1.26 (error
// absoluto 1.5e-7, muy por debajo de medio byte).
struct AeShadow {
  AeRect rect; AeRect source; AeRect excluded; float sigma;
  uint b; uint g; uint r; uint a;
  AeClip clip;
  // T6.7, segunda parte: round 1 con radios; tiles, primer float de su
  // registro de baldosas en la textura de datos.
  uint round; uint tiles;
};

// Phi(-u) para u >= 0, la cola de la normal.
AE_INLINE float ae_phi_tail(float u) {
  float x = u * 0.70710678f;
  float t = 1.0f / (1.0f + 0.3275911f * x);
  float p = t * (0.254829592f + t * (-0.284496736f + t * (1.421413741f + t * (-1.453152027f + t * 1.061405429f))));
  return 0.5f * p * exp(-x * x);
}

// G(-u) = phi(u) - u*Phi(-u) para u >= 0: la integral de Phi desde -inf hasta -u.
AE_INLINE float ae_tail_integral(float u) { return 0.39894228f * exp(-0.5f * u * u) - u * ae_phi_tail(u); }

// La integral de Phi((t-c)/sigma) en [lo, hi], con sigma > 0. Por encima de c
// se resta de la longitud la cola (G(u) = u + G(-u)) para no perder bits.
AE_INLINE float ae_edge_integral(float lo, float hi, float c, float sigma) {
  float ul = (lo - c) / sigma, uh = (hi - c) / sigma;
  if (ul >= 8.0f) return hi - lo;
  if (uh <= -8.0f) return 0.0f;
  if (ul >= 0.0f) return (hi - lo) + sigma * (ae_tail_integral(uh) - ae_tail_integral(ul));
  if (uh <= 0.0f) return sigma * (ae_tail_integral(-uh) - ae_tail_integral(-ul));
  return (hi - c) + sigma * (ae_tail_integral(uh) - ae_tail_integral(-ul));
}

// integral() de shadow_math: la sombra de la caja [a, b] en [lo, hi].
AE_INLINE float ae_shadow_integral(float lo, float hi, float a, float b, float sigma) {
  if (hi <= lo || b <= a) return 0.0f;
  if (sigma == 0.0f) return max(0.0f, min(hi, b) - max(lo, a));
  return ae_edge_integral(lo, hi, a, sigma) - ae_edge_integral(lo, hi, b, sigma);
}

// Un eje: total en [lo, hi] y parte bajo [el, eh], acotados como la CPU.
struct AeAxis { float all; float part; };
AE_INLINE AeAxis ae_shadow_axis(float lo, float hi, float a, float b, float el, float eh, float sigma) {
  AeAxis o;
  o.all = 0.0f; o.part = 0.0f;
  if (lo < hi) {
    o.all = clamp(ae_shadow_integral(lo, hi, a, b, sigma), 0.0f, hi - lo);
    o.part = clamp(ae_shadow_integral(max(lo, el), min(hi, eh), a, b, sigma), 0.0f, o.all);
  }
  return o;
}

#if AE_CLIP_MODE != 0
// clip_row_span de la CPU: el tramo [l, r] de la recta de altura y dentro de
// toda la cadena de recortes; vacío (l > r) fuera de alguna caja.
AE_INLINE float ae_arc(float d, float rx, float ry) { float t = d / ry; return rx * sqrt(max(0.0f, 1.0f - t * t)); }
AE_INLINE AeRect ae_clip_row_span(AeClip c, float y) {
  AeRect s = ae_rect(-3.0e38f, 0.0f, 3.0e38f, 0.0f);
  AE_LOOP for (uint k = 0u; k < c.count; ++k) {
    uint i = c.record + 16u * k;
    AeRect o = ae_clip_box(c, i);
    if (ae_empty(o) || y < o.t || y > o.b) return ae_rect(1.0f, 0.0f, 0.0f, 0.0f);
    float l = o.l, r = o.r;
    if (ae_data(i + 5u) == 0.0f) {
      float R = ae_data(i + 4u);
      if (R > 0.0f) {
        float d = y < o.t + R ? o.t + R - y : (y > o.b - R ? y - (o.b - R) : 0.0f);
        if (d > 0.0f) { float h = ae_arc(d, R, R); l = o.l + R - h; r = o.r - R + h; }
      }
    } else {
      AeCorners q = ae_clip_corners(i);
      if (q.x0 > 0.0f && q.y0 > 0.0f && y < o.t + q.y0) l = max(l, o.l + q.x0 - ae_arc(o.t + q.y0 - y, q.x0, q.y0));
      if (q.x3 > 0.0f && q.y3 > 0.0f && y > o.b - q.y3) l = max(l, o.l + q.x3 - ae_arc(y - (o.b - q.y3), q.x3, q.y3));
      if (q.x1 > 0.0f && q.y1 > 0.0f && y < o.t + q.y1) r = min(r, o.r - q.x1 + ae_arc(o.t + q.y1 - y, q.x1, q.y1));
      if (q.x2 > 0.0f && q.y2 > 0.0f && y > o.b - q.y2) r = min(r, o.r - q.x2 + ae_arc(y - (o.b - q.y2), q.x2, q.y2));
    }
    s.l = max(s.l, l);
    s.r = min(s.r, r);
  }
  return s;
}

// Píxel no central bajo recorte redondeado (clipped_shadow de la CPU): 16
// subfilas; en cada una, las celdas de 1/16 cuyo centro cae en el tramo del
// recorte, que forman un intervalo [a, b) de columnas, y la sombra separable
// en esa banda.
AE_INLINE float ae_clipped_shadow(AeShadow s, float x, float y) {
  float total = 0.0f;
  AE_LOOP for (uint j = 0u; j < 16u; ++j) {
    AeRect span = ae_clip_row_span(s.clip, y + (float(j) + 0.5f) / 16.0f);
    float a = clamp(ceil((span.l - x) * 16.0f - 0.5f), 0.0f, 16.0f);
    float b = clamp(floor((span.r - x) * 16.0f - 0.5f) + 1.0f, 0.0f, 16.0f);
    if (a >= b) continue;
    AeAxis row = ae_shadow_axis(max(y + float(j) / 16.0f, s.rect.t), min(y + float(j + 1u) / 16.0f, s.rect.b),
                                s.source.t, s.source.b, s.excluded.t, s.excluded.b, s.sigma);
    if (row.all == 0.0f) continue;
    AeAxis col = ae_shadow_axis(max(x + a / 16.0f, s.rect.l), min(x + b / 16.0f, s.rect.r),
                                s.source.l, s.source.r, s.excluded.l, s.excluded.r, s.sigma);
    total += row.all * col.all - row.part * col.part;
  }
  return total;
}
#endif

// ---- Sombras exteriores con radios (T6.7, segunda parte) ----------------------
//
// Lejos de las esquinas, una sombra con radios es la rectangular. Cerca de
// ellas el codificador calcula la cobertura en la CPU, con las tablas de
// rounded_shadow.h (los mismos números que el render de CPU), y la guarda en
// el atlas como bytes: una baldosa por esquina, que dura entre cuadros y se
// comparte entre sombras con la misma geometría local. El registro (8 floats
// por baldosa, round baldosas: 4 por esquina, u 8 si un recorte con radio
// corta la sombra): caja local [l, r) x [t, b) en píxeles de la figura,
// página y esquina de la baldosa en el atlas; caja vacía si no hay baldosa.
// Sin atlas (la composición, que no pinta sombras) se queda la rectangular.
AE_INLINE uint ae_shadow_tile(uint record, uint count, float x, float y, uint u) {
#ifdef AE_ATLAS
  AE_LOOP for (uint k = 0u; k < count; ++k) {
    uint i = record + 8u * k;
    float l = ae_data(i), t = ae_data(i + 1u), r = ae_data(i + 2u), b = ae_data(i + 3u);
    if (x >= l && x < r && y >= t && y < b)
      return ae_atlas(uint(ae_data(i + 4u)), uint(ae_data(i + 5u) + (x - l)), uint(ae_data(i + 6u) + (y - t)));
  }
#endif
  return u;
}

AE_INLINE AePixel ae_shadow_shade(AeShadow s, float x, float y) {
  float covered;
#if AE_CLIP_MODE != 0
  AE_BRANCH if (s.clip.count > 0u && !ae_clip_central(s.clip, ae_rect(x, y, x + 1.0f, y + 1.0f))) {
    covered = ae_clipped_shadow(s, x, y);
  } else
#endif
  {
    AeAxis col = ae_shadow_axis(max(x, s.rect.l), min(x + 1.0f, s.rect.r), s.source.l, s.source.r, s.excluded.l, s.excluded.r, s.sigma);
    AeAxis row = ae_shadow_axis(max(y, s.rect.t), min(y + 1.0f, s.rect.b), s.source.t, s.source.b, s.excluded.t, s.excluded.b, s.sigma);
    covered = col.all * row.all - col.part * row.part;
  }
  uint u = ae_unit_byte(covered);
  AE_BRANCH if (s.round != 0u) u = ae_shadow_tile(s.tiles, s.round, x, y, u);
  uint sa = ae_mul(s.a, u);
  AePixel p;
  p.b = ae_mul(s.b, sa);
  p.g = ae_mul(s.g, sa);
  p.r = ae_mul(s.r, sa);
  p.a = sa;
  return p;
}

// ---- Imágenes (T6.8) ---------------------------------------------------------
//
// La rama draw.image de la CPU (render_kernel.h): la cobertura del tramo es
// la de un relleno sin radios (con el recorte), y el color, la muestra
// bilineal en el centro del píxel sobre los texels premultiplicados, con los
// índices acotados a la imagen (no se funde con el tramo siguiente). Luego
// sA = byte(a/255 * opacidad * cobertura) y cada canal min(sA, byte(c/255 *
// opacidad * cobertura)), sin cuantizar antes la cobertura. Quien incluye este
// archivo define AE_IMAGES y ae_image_texel(página, x, y): los cuatro bytes
// B, G, R, A del texel, del menos significativo al más.
#ifdef AE_IMAGES
struct AeImage {
  AeShape shape;
  float sx; float sy; float sw; float sh;  // origen en la imagen, en texels
  uint ax; uint ay; uint iw; uint ih; uint page;
  float opacity;
  // T6.10: capa afín sin remuestrear (0 no, 1 con gx * gy muestras, 2 exacta).
  // El punto de la capa del píxel local (x, y) es q0 + M (x + 0.5, y + 0.5),
  // con M = (dqx/dx, dqy/dx; dqx/dy, dqy/dy) = (mxx, myx; mxy, myy).
  uint affine;
  float mxx; float myx; float mxy; float myy; float qx; float qy;
  uint gx; uint gy;
  // Imagen de más de 2048 texels de lado (hasta 4096): en trozos de 2048 x
  // 2048 del atlas; record es su registro en los datos (4 floats por trozo:
  // página, x, y, 0, por filas de across trozos). 0xFFFFFFFF si no hay trozos.
  uint record; uint across;
};

// Texel (x, y) de la imagen, en trozos o en un solo sitio del atlas.
AE_INLINE uint ae_image_at(AeImage m, uint x, uint y) {
  AE_BRANCH if (m.record != 0xFFFFFFFFu) {
    uint i = m.record + 4u * ((y >> 11u) * m.across + (x >> 11u));
    return ae_image_texel(uint(ae_data(i)), uint(ae_data(i + 1u)) + (x & 2047u), uint(ae_data(i + 2u)) + (y & 2047u));
  }
  return ae_image_texel(m.page, m.ax + x, m.ay + y);
}

AE_INLINE float ae_channel(uint t, uint c) { return float((t >> (8u * c)) & 255u); }
AE_INLINE uint ae_byte_of(float v) { return uint(floor(v * 255.0f + 0.5f)); }

// Texel (i, j) de la capa con cero fuera de ella, como Resample de la CPU.
AE_INLINE uint ae_layer_texel(AeImage m, float i, float j) {
  if (i < 0.0f || j < 0.0f || i >= float(m.iw) || j >= float(m.ih)) return 0u;
  return ae_image_at(m, uint(i), uint(j));
}

// T6.10: el remuestreo de la capa afín (general_render.cpp, Resample::row y,
// con exact, Resample::pixel), en float como Resample::row: los cuatro bytes
// premultiplicados del píxel, B, G, R, A del menos significativo al más.
AE_INLINE uint ae_affine_texel(AeImage m, float x, float y) {
  float cx = m.qx + m.mxx * (x + 0.5f) + m.mxy * (y + 0.5f);
  float cy = m.qy + m.myx * (x + 0.5f) + m.myy * (y + 0.5f);
  if (m.affine == 2u) return ae_layer_texel(m, floor(cx), floor(cy));
  float ab = 0.0f, ag = 0.0f, ar = 0.0f, aa = 0.0f;
  AE_LOOP for (uint j = 0u; j < m.gy; ++j) {
    AE_LOOP for (uint i = 0u; i < m.gx; ++i) {
      float dx = (float(i) + 0.5f) / float(m.gx) - 0.5f, dy = (float(j) + 0.5f) / float(m.gy) - 0.5f;
      float fx = cx + (m.mxx * dx + m.mxy * dy - 0.5f), fy = cy + (m.myx * dx + m.myy * dy - 0.5f);
      float i0 = floor(fx), j0 = floor(fy);
      float t = fx - i0, u = fy - j0;
      uint p00 = ae_layer_texel(m, i0, j0), p10 = ae_layer_texel(m, i0 + 1.0f, j0);
      uint p01 = ae_layer_texel(m, i0, j0 + 1.0f), p11 = ae_layer_texel(m, i0 + 1.0f, j0 + 1.0f);
      float w00 = (1.0f - t) * (1.0f - u), w10 = t * (1.0f - u), w01 = (1.0f - t) * u, w11 = t * u;
      ab += w00 * ae_channel(p00, 0u) + w10 * ae_channel(p10, 0u) + w01 * ae_channel(p01, 0u) + w11 * ae_channel(p11, 0u);
      ag += w00 * ae_channel(p00, 1u) + w10 * ae_channel(p10, 1u) + w01 * ae_channel(p01, 1u) + w11 * ae_channel(p11, 1u);
      ar += w00 * ae_channel(p00, 2u) + w10 * ae_channel(p10, 2u) + w01 * ae_channel(p01, 2u) + w11 * ae_channel(p11, 2u);
      aa += w00 * ae_channel(p00, 3u) + w10 * ae_channel(p10, 3u) + w01 * ae_channel(p01, 3u) + w11 * ae_channel(p11, 3u);
    }
  }
  float inv = 1.0f / float(m.gx * m.gy);
  uint a = uint(clamp(floor(aa * inv + 0.5f), 0.0f, 255.0f));
  uint b = min(a, uint(clamp(floor(ab * inv + 0.5f), 0.0f, 255.0f)));
  uint g = min(a, uint(clamp(floor(ag * inv + 0.5f), 0.0f, 255.0f)));
  uint r = min(a, uint(clamp(floor(ar * inv + 0.5f), 0.0f, 255.0f)));
  return b | (g << 8u) | (r << 16u) | (a << 24u);
}

AE_INLINE AePixel ae_image_shade(AeImage m, float x, float y) {
  AePixel p;
  p.b = 0u; p.g = 0u; p.r = 0u; p.a = 0u;
  float cov = clamp(ae_shape_coverage(m.shape, x, y), 0.0f, 1.0f);
  if (!(cov > 0.0f)) return p;
  // La CPU pinta las teselas remuestreadas 1:1 por esta misma rama: cada
  // píxel es su texel entero (las muestras bilineales caen en su centro).
  AE_BRANCH if (m.affine != 0u) {
    uint q = ae_affine_texel(m, x, y);
    float kq = m.opacity * cov / 255.0f;
    p.a = ae_byte_of(ae_channel(q, 3u) * kq);
    p.b = min(p.a, ae_byte_of(ae_channel(q, 0u) * kq));
    p.g = min(p.a, ae_byte_of(ae_channel(q, 1u) * kq));
    p.r = min(p.a, ae_byte_of(ae_channel(q, 2u) * kq));
    return p;
  }
  AeRect d = m.shape.original;
  float u = m.sx + (x + 0.5f - d.l) * m.sw / (d.r - d.l);
  float v = m.sy + (y + 0.5f - d.t) * m.sh / (d.b - d.t);
  float fx = u - 0.5f, fy = v - 0.5f;
  float i0 = floor(fx), j0 = floor(fy);
  float t = fx - i0, s = fy - j0;
  float wmax = float(m.iw) - 1.0f, hmax = float(m.ih) - 1.0f;
  uint x0 = uint(clamp(i0, 0.0f, wmax)), x1 = uint(clamp(i0 + 1.0f, 0.0f, wmax));
  uint y0 = uint(clamp(j0, 0.0f, hmax)), y1 = uint(clamp(j0 + 1.0f, 0.0f, hmax));
  uint p00 = ae_image_at(m, x0, y0), p10 = ae_image_at(m, x1, y0);
  uint p01 = ae_image_at(m, x0, y1), p11 = ae_image_at(m, x1, y1);
  float w00 = (1.0f - t) * (1.0f - s), w10 = t * (1.0f - s), w01 = (1.0f - t) * s, w11 = t * s;
  float k = m.opacity * cov / 255.0f;
  float sa = w00 * ae_channel(p00, 3u) + w10 * ae_channel(p10, 3u) + w01 * ae_channel(p01, 3u) + w11 * ae_channel(p11, 3u);
  float sb = w00 * ae_channel(p00, 0u) + w10 * ae_channel(p10, 0u) + w01 * ae_channel(p01, 0u) + w11 * ae_channel(p11, 0u);
  float sg = w00 * ae_channel(p00, 1u) + w10 * ae_channel(p10, 1u) + w01 * ae_channel(p01, 1u) + w11 * ae_channel(p11, 1u);
  float sr = w00 * ae_channel(p00, 2u) + w10 * ae_channel(p10, 2u) + w01 * ae_channel(p01, 2u) + w11 * ae_channel(p11, 2u);
  p.a = ae_byte_of(sa * k);
  p.b = min(p.a, ae_byte_of(sb * k));
  p.g = min(p.a, ae_byte_of(sg * k));
  p.r = min(p.a, ae_byte_of(sr * k));
  return p;
}
#endif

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


// ---- Bordes por lado (T6.4, segundo y tercer paso) ---------------------------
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
  // T6.4, tercer paso: radios exteriores e interiores. curved: el grupo tiene
  // radios y la CPU lo pinta como figura con esquinas (d.elliptic).
  AeCorners oc; AeCorners ic; uint curved;
  // T6.4, cuarto paso: primer float de la geometría de rounded_dash en
  // DrawList::data (ae_data), o AE_NO_DASH si el grupo no la lleva.
  uint dash;
  // T6.4, quinto paso: primer float de los discos de rounded_dot, o AE_NO_DASH.
  uint dot;
  // T6.9: recortes redondeados activos.
  AeClip clip;
};
#define AE_NO_DASH 4294967295u
// Texels del registro de rounded_dash (encoder.h, dash_record_texels).
#define AE_DASH_TEXELS 82u
#ifndef AE_ARC_MODE
#define AE_ARC_MODE 0
#endif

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

// floor(a / b) con b > 0, exacto aunque la división no lo sea: Direct3D 11
// admite 2,5 ULP de error en `/`, así que en una GPU real un cociente que es
// entero justo puede quedar una pizca por debajo. Se corrige con productos,
// exactos con las coordenadas en rejilla fina de las escenas.
AE_INLINE float ae_floor_div(float a, float b) {
  float q = floor(a / b);
  if ((q + 1.0f) * b <= a) return q + 1.0f;
  if (q * b > a) return q - 1.0f;
  return q;
}

// border_math::dot: puntos redondos de diámetro el grosor.
AE_INLINE bool ae_dot(AeBorder g, int s, float x, float y) {
  float t = ae_thickness(g, s), length = ae_side_length(g, s);
  float u = ae_along(g, s, x, y), v = ae_depth(g, s, x, y) - t / 2.0f;
  float c = length / 2.0f;
  if (length > t) {
    // floor((largo - t) / 2t + 1/2) = floor(largo / 2t), sin depender de la división.
    float n = max(1.0f, ae_floor_div(length, 2.0f * t));
    float q = (length - t) / n;
    c = t / 2.0f + q * clamp(floor((u - t / 2.0f) / q + 0.5f), 0.0f, n);
  }
  float e = u - c;
  return e * e + v * v <= t * t / 4.0f;
}

// border_math::dash: trazos de unos tres grosores repartidos por igual.
// La CPU mira |fase - round(fase)| < 1/4 con fase = u / (largo / n). Aquí
// sin dividir: |u·n - m·largo|·4 < largo, la misma prueba multiplicada por el
// largo. Una muestra justo en el extremo de un trazo (fase de 1/4 exacta)
// queda fuera, como en la CPU, también en hardware (T6.4, "bordes aleatorios
// 8" en una GTX 1650 SUPER: 7 píxeles con la división aproximada).
AE_INLINE bool ae_dash(AeBorder g, int s, float x, float y) {
  float t = ae_thickness(g, s), length = ae_side_length(g, s);
  float n = max(1.0f, ae_floor_div(length + 3.0f * t, 6.0f * t));
  float un = ae_along(g, s, x, y) * n;
  float m = floor(un / length + 0.5f);
  return abs(un - m * length) * 4.0f < length;
}

// ---- Discontinuo con radios (T6.4, cuarto paso) -----------------------------
//
// software/rounded_dash.h: la posición a lo largo del lado se mide en
// longitud de arco sobre el contorno exterior redondeado. La geometría
// (Geometry: cuatro esquinas con sus tablas de 33 nodos y cuatro lados) la
// calcula el codificador con rounded_dash::make, en double, y la deja en
// DrawList::data con las posiciones relativas a la esquina superior izquierda
// de la caja exterior. Aquí solo se evalúa: arc (búsqueda en la tabla más
// Gauss-Legendre de 4 puntos), angle y position, en float.
//
// Registro (en floats, desde g.dash): esquina k en 76k: redonda, rx, ry, cx,
// cy, sx, sy, split, at_split, quarter, theta[33], length[33]; lado s en
// 304 + 6s: length, period, start_part, straight_start, straight_end,
// end_part. El includer define ae_data(i): el float i de DrawList::data.
#define AE_DASH_CORNER 76u
#define AE_DASH_SIDES 304u
#define AE_DASH_NODES 32u

// atan2(y, x) con x, y >= 0 (primer cuadrante), que es lo único que usa
// rounded_dash. vkd3d no tiene atan2 ni atan: una aproximación de orden bajo
// y dos pasos de Newton con sin y cos, que dejan el error en el del float.
AE_INLINE float ae_atan2_q1(float y, float x) {
  if (!(x > 0.0f) && !(y > 0.0f)) return 0.0f;
  float z = min(x, y) / max(x, y);
  float a = z * (0.78539816f + 0.273f * (1.0f - z));
  if (y > x) a = 1.57079633f - a;
  AE_LOOP for (int i = 0; i < 2; ++i) {
    float c = cos(a), s = sin(a);
    a = a + (y * c - x * s) / (x * c + y * s);
  }
  return clamp(a, 0.0f, 1.57079633f);
}

AE_INLINE float ae_dash_speed(uint k, float u) {
  float a = ae_data(k + 1u) * sin(u), b = ae_data(k + 2u) * cos(u);
  return sqrt(a * a + b * b);
}

AE_INLINE float ae_dash_gauss4(uint k, float lo, float hi) {
  float m = (lo + hi) / 2.0f, h = (hi - lo) / 2.0f;
  float s = 0.3478548451374538f * ae_dash_speed(k, m - h * 0.8611363115940526f);
  s = s + 0.6521451548625461f * ae_dash_speed(k, m - h * 0.3399810435848563f);
  s = s + 0.6521451548625461f * ae_dash_speed(k, m + h * 0.3399810435848563f);
  s = s + 0.3478548451374538f * ae_dash_speed(k, m + h * 0.8611363115940526f);
  return s * h;
}

// rounded_dash::arc: longitud de arco del ángulo 0 a t (k: primer float de la esquina).
AE_INLINE float ae_dash_arc(uint k, float t) {
  uint i = 0u;
  AE_LOOP for (uint step = 16u; step > 0u; step = step / 2u) {
    if (i + step < AE_DASH_NODES && ae_data(k + 10u + i + step) <= t) i = i + step;
  }
  return ae_data(k + 43u + i) + ae_dash_gauss4(k, ae_data(k + 10u + i), t);
}

AE_INLINE float ae_dash_angle(uint k, float x, float y) {
  float qx = ae_data(k + 5u) * (x - ae_data(k + 3u)) / ae_data(k + 1u);
  float qy = ae_data(k + 6u) * (y - ae_data(k + 4u)) / ae_data(k + 2u);
  return ae_atan2_q1(max(qy, 0.0f), max(qx, 0.0f));
}

// rounded_dash::position, con (x, y) relativos a la esquina de la caja exterior.
AE_INLINE float ae_dash_position(uint d, int s, float x, float y) {
  uint side = d + AE_DASH_SIDES + 6u * uint(s);
  bool horizontal = s % 2 == 0;
  float coord = horizontal ? x : y;
  uint a = d + AE_DASH_CORNER * (s == 2 ? 3u : uint(s == 1 ? 1 : 0));
  uint z = d + AE_DASH_CORNER * (s == 3 ? 3u : uint(s == 0 ? 1 : 2));
  float start_part = ae_data(side + 2u), straight_start = ae_data(side + 3u), straight_end = ae_data(side + 4u);
  if (ae_data(a) > 0.0f && coord < straight_start) {
    float l = ae_dash_arc(a, ae_dash_angle(a, x, y)), at = ae_data(a + 8u);
    return horizontal ? l - at : at - l;
  }
  if (ae_data(z) > 0.0f && coord > straight_end) {
    float l = ae_dash_arc(z, ae_dash_angle(z, x, y)), at = ae_data(z + 8u);
    return start_part + (straight_end - straight_start) + (ae_data(side + 5u) - (horizontal ? l - at : at - l));
  }
  return start_part + (coord - straight_start);
}

AE_INLINE bool ae_rounded_dash(AeBorder g, int s, float x, float y) {
  float phase = ae_dash_position(g.dash, s, x - g.outer.l, y - g.outer.t) / ae_data(g.dash + AE_DASH_SIDES + 6u * uint(s) + 1u);
  return abs(phase - floor(phase + 0.5f)) < 0.25f;
}

// T6.4, quinto paso: punteado con radios, los discos de rounded_dot::make.
// La CPU calcula los centros una vez por grupo (en double); el codificador los
// escribe en DrawList::data relativos a la esquina superior izquierda de la
// caja exterior y el shader solo prueba los candidatos de la muestra, como
// rounded_dot::paints.
//
// Registro (en floats, desde g.dot): lado s en 16s: con radios (0 o 1),
// radius, r2, n, step, start_arc, straight, start_round, end_round, origin,
// line, first, count; centros fuera del tramo recto desde 64 + 2 * first, x e
// y, ordenados a lo largo del lado. Un lado sin radios (0) usa ae_dot.
#define AE_DOT_SIDES 64u
#define AE_DOT_MARGIN (1.0f / 1024.0f)

AE_INLINE bool ae_dot_straight(float c, float start_arc, float straight, bool start_round, bool end_round) {
  return !(start_round && c < start_arc) && !(end_round && c > start_arc + straight);
}

AE_INLINE float ae_dot_center_along(uint d, uint i, bool horizontal) {
  return ae_data(d + AE_DOT_SIDES + 2u * i + (horizontal ? 0u : 1u));
}

AE_INLINE bool ae_rounded_dot(AeBorder g, int s, float x, float y) {
  uint d = g.dot, h = d + 16u * uint(s);
  if (ae_data(h) == 0.0f) return ae_dot(g, s, x, y);
  bool horizontal = s % 2 == 0;
  float lx = x - g.outer.l, ly = y - g.outer.t;
  float radius = ae_data(h + 1u), r2 = ae_data(h + 2u), count_n = ae_data(h + 3u), pitch = ae_data(h + 4u);
  float start_arc = ae_data(h + 5u), straight = ae_data(h + 6u);
  bool start_round = ae_data(h + 7u) != 0.0f, end_round = ae_data(h + 8u) != 0.0f;
  float origin = ae_data(h + 9u), line_at = ae_data(h + 10u);
  uint first = uint(ae_data(h + 11u)), count = uint(ae_data(h + 12u));
  float at = horizontal ? lx : ly, across = horizontal ? ly : lx;
  float reach = radius + AE_DOT_MARGIN;
  // Tramo recto: centros k * pitch. El paso es de al menos 1,5 grosores salvo
  // con n == 1, así que a menos de un radio quedan como mucho dos o tres.
  if (count_n > 0.0f) {
    float u = start_arc + (at - origin);
    float klo = max(0.0f, ceil((u - reach) / pitch)), khi = min(count_n, floor((u + reach) / pitch));
    AE_LOOP for (uint i = 0u; i < 4u; ++i) {
      float k = klo + float(i);
      if (k > khi) break;
      float c = pitch * k;
      if (!ae_dot_straight(c, start_arc, straight, start_round, end_round)) continue;
      float e = at - (origin + (c - start_arc)), v = across - line_at;
      if (e * e + v * v <= r2) return true;
    }
  }
  // Centros en las esquinas: el primero con coordenada a lo largo >= at -
  // reach (búsqueda binaria; count < 2^15) y los siguientes hasta at + reach.
  uint lo = 0u;
  AE_LOOP for (uint b = 16384u; b > 0u; b = b / 2u) {
    if (lo + b <= count && ae_dot_center_along(d, first + lo + b - 1u, horizontal) < at - reach) lo = lo + b;
  }
  AE_LOOP for (uint j = lo; j < count; ++j) {
    float cx = ae_data(d + AE_DOT_SIDES + 2u * (first + j)), cy = ae_data(d + AE_DOT_SIDES + 2u * (first + j) + 1u);
    if ((horizontal ? cx : cy) > at + reach) break;
    float ex = lx - cx, ey = ly - cy;
    if (ex * ex + ey * ey <= r2) return true;
  }
  return false;
}

// border_math::shade: 0 si la muestra no pinta; si pinta, el factor de r, g y b.
AE_INLINE float ae_shade_side(AeBorder g, int s, uint style, float x, float y) {
  float t = ae_thickness(g, s);
  bool top_left = s == 0 || s == 3;
  if (style == AE_DOTTED) return ae_dot(g, s, x, y) ? 1.0f : 0.0f;
  if (style == AE_DOUBLE) {
    if (!(t >= 3.0f)) return 1.0f;
    // d < t/3 o d >= t - t/3, multiplicado por 3 para no depender de la
    // división (exacta en la CPU cuando t/3 cae en la rejilla).
    float d3 = 3.0f * ae_depth(g, s, x, y);
    return d3 < t || d3 >= 2.0f * t ? 1.0f : 0.0f;
  }
  if (style == AE_GROOVE || style == AE_RIDGE) {
    if (!(t >= 2.0f)) return 1.0f;
    bool dark = style == AE_GROOVE ? top_left : !top_left;
    return (2.0f * ae_depth(g, s, x, y) < t) == dark ? 0.65f : 1.35f;
  }
  if (style == AE_INSET) return top_left ? 0.65f : 1.35f;
  if (style == AE_OUTSET) return top_left ? 1.35f : 0.65f;
  return 1.0f;
}

// ---- Bordes con radios (T6.4, tercer paso) -----------------------------------
//
// render_kernel.h, rounded_border_owner: fuera de la caja interior abierta,
// el lado de border_math::owner; dentro, solo las cajas de esquina del hueco,
// donde decide la diagonal de esa esquina (del vértice exterior al interior)
// con el mismo desempate y sin los lados de grosor 0.
AE_INLINE int ae_rounded_owner(AeBorder g, float x, float y) {
  float il = g.inner.l, it = g.inner.t, ir = g.inner.r, ib = g.inner.b;
  if (!(x > il && x < ir && y > it && y < ib)) return ae_owner(g, x, y);
  int k = -1;
  if (x < il + g.ic.x0 && y < it + g.ic.y0) k = 0;
  else if (x > ir - g.ic.x1 && y < it + g.ic.y1) k = 1;
  else if (x > ir - g.ic.x2 && y > ib - g.ic.y2) k = 2;
  else if (x < il + g.ic.x3 && y > ib - g.ic.y3) k = 3;
  if (k < 0) return -1;
  int next = k, previous = (k + 3) % 4;
  bool has_next = ae_thickness(g, next) > 0.0f, has_previous = ae_thickness(g, previous) > 0.0f;
  if (!has_next && !has_previous) return -1;
  if (!has_previous) return next;
  if (!has_next) return previous;
  float ax = ae_vertex_x(g.outer, k), ay = ae_vertex_y(g.outer, k);
  float bx = ae_vertex_x(g.inner, k), by = ae_vertex_y(g.inner, k);
  if (next < previous) return ae_edge(bx, by, ax, ay, x, y) ? next : previous;
  return ae_edge(ax, ay, bx, by, x, y) ? previous : next;
}

// Lo que border_math::inside_inset encoge cada lado: un tercio (kind 0), dos
// tercios (1) o la mitad (2) de su grosor.
AE_INLINE float ae_inset_amount(AeBorder g, int s, uint kind) {
  float w = ae_thickness(g, s);
  if (kind == 0u) return w / 3.0f;
  if (kind == 1u) return w - w / 3.0f;
  return w / 2.0f;
}

// La muestra cae fuera de la elipse (rx, ry) de centro (cx, cy).
AE_INLINE bool ae_inset_cut(float x, float y, float cx, float cy, float rx, float ry) {
  float dx = x - cx, dy = y - cy;
  return dx * dx * (ry * ry) + dy * dy * (rx * rx) > (rx * rx) * (ry * ry);
}

// border_math::inside_inset: dentro del contorno intermedio, la caja exterior
// encogida en cada lado lo que da kind y cada radio exterior menos lo que
// encoge el lado que lo acorta, sin bajar de 0.
AE_INLINE bool ae_inside_inset(AeBorder g, uint kind, float x, float y) {
  float wt = ae_inset_amount(g, 0, kind), wr = ae_inset_amount(g, 1, kind);
  float wb = ae_inset_amount(g, 2, kind), wl = ae_inset_amount(g, 3, kind);
  if (!(ae_depth(g, 0, x, y) >= wt && ae_depth(g, 1, x, y) >= wr && ae_depth(g, 2, x, y) >= wb && ae_depth(g, 3, x, y) >= wl))
    return false;
  float l = g.outer.l + wl, t = g.outer.t + wt, r = g.outer.r - wr, b = g.outer.b - wb;
  float rx0 = max(0.0f, g.oc.x0 - wl), rx1 = max(0.0f, g.oc.x1 - wr), rx2 = max(0.0f, g.oc.x2 - wr), rx3 = max(0.0f, g.oc.x3 - wl);
  float ry0 = max(0.0f, g.oc.y0 - wt), ry1 = max(0.0f, g.oc.y1 - wt), ry2 = max(0.0f, g.oc.y2 - wb), ry3 = max(0.0f, g.oc.y3 - wb);
  float cx0 = l + rx0, cx1 = r - rx1, cx2 = r - rx2, cx3 = l + rx3;
  float cy0 = t + ry0, cy1 = t + ry1, cy2 = b - ry2, cy3 = b - ry3;
  if (x < cx0 && y < cy0 && ae_inset_cut(x, y, cx0, cy0, rx0, ry0)) return false;
  if (x > cx1 && y < cy1 && ae_inset_cut(x, y, cx1, cy1, rx1, ry1)) return false;
  if (x > cx2 && y > cy2 && ae_inset_cut(x, y, cx2, cy2, rx2, ry2)) return false;
  if (x < cx3 && y > cy3 && ae_inset_cut(x, y, cx3, cy3, rx3, ry3)) return false;
  return true;
}

// border_math::shade_rounded: el doble y el relieve se parten por contornos
// redondeados intermedios; el resto, como ae_shade_side.
AE_INLINE float ae_shade_rounded(AeBorder g, int s, uint style, float x, float y) {
  float t = ae_thickness(g, s);
  bool top_left = s == 0 || s == 3;
  if (style == AE_DOUBLE) {
    if (!(t >= 3.0f)) return 1.0f;
    return !ae_inside_inset(g, 0u, x, y) || ae_inside_inset(g, 1u, x, y) ? 1.0f : 0.0f;
  }
  if (style == AE_GROOVE || style == AE_RIDGE) {
    if (!(t >= 2.0f)) return 1.0f;
    bool dark = style == AE_GROOVE ? top_left : !top_left;
    return (!ae_inside_inset(g, 2u, x, y)) == dark ? 0.65f : 1.35f;
  }
  return ae_shade_side(g, s, style, x, y);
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
  bool curved = g.curved != 0u;
  // Píxel entero dentro de la caja interior (y, con radios, fuera de sus
  // cajas de esquina): no pinta.
  if (b.l >= g.inner.l && b.r <= g.inner.r && b.t >= g.inner.t && b.b <= g.inner.b && (!curved || ae_outside_corners(b, g.inner, g.ic)))
    return p;
  float sb = 0.0f, sg = 0.0f, sr = 0.0f, sa = 0.0f;
  float w = b.r - b.l, h = b.b - b.t;
  // T6.9: un píxel que no es central al recorte redondeado se muestrea entero
  // y cada muestra prueba el recorte.
  bool clipped = false;
#if AE_CLIP_MODE != 0
  clipped = g.clip.count > 0u && !ae_clip_central(g.clip, b);
#endif
  // Interior de banda: píxel entero entre las prolongaciones de la caja
  // interior y, con radios, fuera de las cajas de esquina exteriores. Ahí las
  // 256 muestras están en el anillo y son del lado de la banda.
  int band = !clipped && b.l == x && b.r == x + 1.0f && b.t == y && b.b == y + 1.0f && (!curved || ae_outside_corners(b, g.outer, g.oc))
                 ? ae_band_side(g.outer, g.inner, x, y)
                 : -1;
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
#if AE_CLIP_MODE != 0
        if (clipped && !ae_clip_contains(g.clip, px, py)) continue;
#endif
        // En el interior de banda todas las muestras son del lado `band`.
        int side = band;
        if (side < 0) {
          if (curved) {
            if (!ae_corner_inside(g.outer, g.oc, px, py)) continue;
            if (px >= g.inner.l && px <= g.inner.r && py >= g.inner.t && py <= g.inner.b && ae_corner_inside(g.inner, g.ic, px, py)) continue;
            side = ae_rounded_owner(g, px, py);
          } else {
            if (px >= g.inner.l && px <= g.inner.r && py >= g.inner.t && py <= g.inner.b) continue;
            side = ae_owner(g, px, py);
          }
          if (side < 0) continue;
        }
        uint style = ae_border_style(g, side);
        if (style == 0u) continue;
        bool round_dot = false;
#if AE_ARC_MODE == 1
        round_dot = style == AE_DOTTED;
#elif AE_ARC_MODE == 2
        round_dot = style == AE_DOTTED && g.dot != AE_NO_DASH;
#endif
        if (round_dot) {
          // Con radios, el punteado son los discos de rounded_dot, también en
          // el interior de banda (rounded_dot::block da lo mismo).
          if (!ae_rounded_dot(g, side, px, py)) continue;
        }
        if (style == AE_DASHED) {
          // AE_ARC_MODE: 0 (border_ps) solo lados rectos; 1 (border_arc_ps)
          // solo longitud de arco; 2 (emulador) según el grupo. El
          // preprocesador quita el código que cada pixel shader no usa.
#if AE_ARC_MODE == 1
          bool on = ae_rounded_dash(g, side, px, py);
#elif AE_ARC_MODE == 2
          bool on = g.dash != AE_NO_DASH ? ae_rounded_dash(g, side, px, py) : ae_dash(g, side, px, py);
#else
          bool on = ae_dash(g, side, px, py);
#endif
          if (!on) continue;
        }
        float a = ae_pick(g.a0, g.a1, g.a2, g.a3, side);
        float cb = ae_pick(g.b0, g.b1, g.b2, g.b3, side);
        float cg = ae_pick(g.g0, g.g1, g.g2, g.g3, side);
        float cr = ae_pick(g.r0, g.r1, g.r2, g.r3, side);
        if (style != AE_SOLID && style != AE_DASHED && !round_dot) {
          // En el interior de banda la CPU usa el tono de los lados rectos
          // (es el mismo que el redondeado ahí).
          float f = curved && band < 0 ? ae_shade_rounded(g, side, style, px, py) : ae_shade_side(g, side, style, px, py);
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
