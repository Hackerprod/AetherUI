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

#endif
