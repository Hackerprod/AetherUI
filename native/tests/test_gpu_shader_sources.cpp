// Render propio, Fase 6 (T6.3): los shaders compilados que van en el
// repositorio (gpu/shaders/compiled/*.h) corresponden a las fuentes actuales.
//
// Cada cabecera la escribe gpu/hlslc/hlslc con una línea
// "// aether-hlsl-source <archivo> <fnv1a64>" por cada fuente que leyó el
// compilador. Si alguien cambia shape.hlsl, composite.hlsl o coverage.hlsli
// sin ejecutar native/scripts/compile_gpu_shaders.sh, esta prueba falla en
// Linux antes de que el binario de Windows lleve un shader viejo.
// Además comprueba que el código es DXBC (cabecera "DXBC") y que están los
// trece shaders que carga el dispositivo (T6.5: los dos de glifos; T6.6: los
// dos de degradados; T6.11: los siete del filtro de fondo).
#include "../src/rendering/gpu/shaders/compiled/backdrop_over_ps.h"
#include "../src/rendering/gpu/shaders/compiled/backdrop_colors_ps.h"
#include "../src/rendering/gpu/shaders/compiled/backdrop_halve_ps.h"
#include "../src/rendering/gpu/shaders/compiled/backdrop_gauss_h_ps.h"
#include "../src/rendering/gpu/shaders/compiled/backdrop_gauss_v_ps.h"
#include "../src/rendering/gpu/shaders/compiled/backdrop_shape_ps.h"
#include "../src/rendering/gpu/shaders/compiled/backdrop_shape_clip_ps.h"
#include "../src/rendering/gpu/shaders/compiled/border_arc_clip_ps.h"
#include "../src/rendering/gpu/shaders/compiled/border_arc_ps.h"
#include "../src/rendering/gpu/shaders/compiled/border_clip_ps.h"
#include "../src/rendering/gpu/shaders/compiled/border_ps.h"
#include "../src/rendering/gpu/shaders/compiled/composite_ps.h"
#include "../src/rendering/gpu/shaders/compiled/composite_vs.h"
#include "../src/rendering/gpu/shaders/compiled/glyph_clip_ps.h"
#include "../src/rendering/gpu/shaders/compiled/glyph_ps.h"
#include "../src/rendering/gpu/shaders/compiled/gradient_clip_ps.h"
#include "../src/rendering/gpu/shaders/compiled/gradient_ps.h"
#include "../src/rendering/gpu/shaders/compiled/shape_clip_ps.h"
#include "../src/rendering/gpu/shaders/compiled/shape_ps.h"
#include "../src/rendering/gpu/shaders/compiled/shape_vs.h"
#include "../src/rendering/gpu/shaders/compiled/shadow_clip_ps.h"
#include "../src/rendering/gpu/shaders/compiled/image_ps.h"
#include "../src/rendering/gpu/shaders/compiled/image_clip_ps.h"
#include "../src/rendering/gpu/shaders/compiled/shadow_ps.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace {
int failures = 0;
void require(bool ok, const std::string& what) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what.c_str()); ++failures; }
}

std::uint64_t fnv(const std::string& text) {
  std::uint64_t h = 1469598103934665603ull;
  for (const unsigned char c : text) {
    if (c == '\r') continue;
    h ^= c;
    h *= 1099511628211ull;
  }
  return h;
}

bool read(const std::string& path, std::string& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::ostringstream s;
  s << in.rdbuf();
  out = s.str();
  return true;
}

void check_header(const std::string& dir, const std::string& header, const std::string& main_source) {
  std::string text;
  if (!read(dir + "/compiled/" + header, text)) { require(false, header + ": no se puede leer"); return; }
  std::istringstream lines(text);
  std::string line;
  int sources = 0;
  bool main_seen = false, compiler_seen = false;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::string tag = "// aether-hlsl-source ";
    if (line.rfind(tag, 0) == 0) {
      std::istringstream f(line.substr(tag.size()));
      std::string name, hash;
      f >> name >> hash;
      std::string source;
      if (!read(dir + "/" + name, source)) { require(false, header + ": falta la fuente " + name); continue; }
      char now[17];
      std::snprintf(now, sizeof now, "%016llx", static_cast<unsigned long long>(fnv(source)));
      require(hash == now, header + ": " + name + " cambio sin regenerar los shaders (native/scripts/compile_gpu_shaders.sh)");
      ++sources;
      main_seen |= name == main_source;
    }
    compiler_seen |= line.rfind("// aether-hlsl-compiler ", 0) == 0;
  }
  require(sources >= 2 && main_seen, header + ": no registra sus fuentes");
  require(compiler_seen, header + ": no dice que compilador lo genero");
}

template <std::size_t N>
void check_bytecode(const char* name, const unsigned char (&code)[N]) {
  require(N > 32 && std::memcmp(code, "DXBC", 4) == 0, std::string(name) + ": no es DXBC");
  // Tamaño total declarado en la cabecera DXBC (bytes 24..27).
  const std::uint32_t declared = std::uint32_t(code[24]) | std::uint32_t(code[25]) << 8 | std::uint32_t(code[26]) << 16 | std::uint32_t(code[27]) << 24;
  require(declared == N, std::string(name) + ": tamano declarado distinto del embebido");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) { std::fprintf(stderr, "uso: %s <carpeta gpu/shaders>\n", argv[0]); return 2; }
  const std::string dir = argv[1];
  check_header(dir, "shape_vs.h", "shape.hlsl");
  check_header(dir, "shape_ps.h", "shape.hlsl");
  check_header(dir, "border_ps.h", "shape.hlsl");
  check_header(dir, "border_arc_ps.h", "border_arc.hlsl");
  check_header(dir, "shape_clip_ps.h", "shape_clip.hlsl");
  check_header(dir, "border_clip_ps.h", "shape_clip.hlsl");
  check_header(dir, "border_arc_clip_ps.h", "border_arc_clip.hlsl");
  check_header(dir, "glyph_ps.h", "shape.hlsl");
  check_header(dir, "glyph_clip_ps.h", "shape_clip.hlsl");
  check_header(dir, "gradient_ps.h", "shape.hlsl");
  check_header(dir, "gradient_clip_ps.h", "shape_clip.hlsl");
  check_header(dir, "shadow_ps.h", "shape.hlsl");
  check_header(dir, "shadow_clip_ps.h", "shape_clip.hlsl");
  check_header(dir, "image_ps.h", "shape.hlsl");
  check_header(dir, "image_clip_ps.h", "shape_clip.hlsl");
  check_header(dir, "composite_vs.h", "composite.hlsl");
  check_header(dir, "composite_ps.h", "composite.hlsl");
  check_header(dir, "backdrop_over_ps.h", "backdrop.hlsl");
  check_header(dir, "backdrop_colors_ps.h", "backdrop.hlsl");
  check_header(dir, "backdrop_halve_ps.h", "backdrop.hlsl");
  check_header(dir, "backdrop_gauss_h_ps.h", "backdrop.hlsl");
  check_header(dir, "backdrop_gauss_v_ps.h", "backdrop.hlsl");
  check_header(dir, "backdrop_shape_ps.h", "backdrop_shape.hlsl");
  check_header(dir, "backdrop_shape_clip_ps.h", "backdrop_shape_clip.hlsl");
  namespace sh = aether::rendering::gpu::shaders;
  check_bytecode("shape_vs", sh::shape_vs);
  check_bytecode("shape_ps", sh::shape_ps);
  check_bytecode("border_ps", sh::border_ps);
  check_bytecode("border_arc_ps", sh::border_arc_ps);
  check_bytecode("shape_clip_ps", sh::shape_clip_ps);
  check_bytecode("border_clip_ps", sh::border_clip_ps);
  check_bytecode("border_arc_clip_ps", sh::border_arc_clip_ps);
  check_bytecode("glyph_ps", sh::glyph_ps);
  check_bytecode("glyph_clip_ps", sh::glyph_clip_ps);
  check_bytecode("gradient_ps", sh::gradient_ps);
  check_bytecode("gradient_clip_ps", sh::gradient_clip_ps);
  check_bytecode("shadow_ps", sh::shadow_ps);
  check_bytecode("shadow_clip_ps", sh::shadow_clip_ps);
  check_bytecode("image_ps", sh::image_ps);
  check_bytecode("image_clip_ps", sh::image_clip_ps);
  check_bytecode("composite_vs", sh::composite_vs);
  check_bytecode("composite_ps", sh::composite_ps);
  check_bytecode("backdrop_over_ps", sh::backdrop_over_ps);
  check_bytecode("backdrop_colors_ps", sh::backdrop_colors_ps);
  check_bytecode("backdrop_halve_ps", sh::backdrop_halve_ps);
  check_bytecode("backdrop_gauss_h_ps", sh::backdrop_gauss_h_ps);
  check_bytecode("backdrop_gauss_v_ps", sh::backdrop_gauss_v_ps);
  check_bytecode("backdrop_shape_ps", sh::backdrop_shape_ps);
  check_bytecode("backdrop_shape_clip_ps", sh::backdrop_shape_clip_ps);
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::puts("OK");
  return 0;
}
