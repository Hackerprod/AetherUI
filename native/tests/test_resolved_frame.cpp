// T1.1: cuadro resuelto. Comprueba la validación estructural, la estabilidad
// del volcado de depuración y los bytes por operación.
//
// Uso: test_resolved_frame <volcado-de-referencia> [--update]
#include "rendering/resolved/resolved_frame.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>

namespace r = aether::rendering::resolved;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { std::printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while(0)

static r::Operation op(r::OperationKind kind, r::Index payload, r::Index transform = 0, r::Index clip = r::none,
                       float opacity = 1, r::Role role = r::Role::content) {
 static std::uint32_t next = 0;
 r::Operation o; o.source = next++ % 14; o.kind = kind; o.payload = payload; o.transform = transform; o.clip = clip; o.opacity = opacity; o.role = role; return o;
}
static r::Paint solid(float red, float green, float blue, float alpha) { r::Paint p; p.color = {red, green, blue, alpha}; return p; }
static r::Radii all(double v) { return {{v, v}, {v, v}, {v, v}, {v, v}}; }

// Un cuadro de 256x160 píxeles a escala 2 con la traducción de las 19
// etiquetas de la display list pública, una por una.
static r::Frame sample() {
 r::Frame f; f.width = 256; f.height = 160; f.device_scale = 2;
 const r::Matrix scale{2, 0, 0, 2, 0, 0};
 f.transforms.push_back({r::none, r::none, scale, scale});                       // 0: raíz con la escala del dispositivo
 // PUSH_TRANSFORM / POP_TRANSFORM: giro de 90 grados alrededor de (64,40).
 const r::Matrix turn{0, 1, -1, 0, 104, -24};
 f.transforms.push_back({0, r::none, turn, r::compose(turn, scale)});            // 1
 // PUSH_SCROLL_OFFSET / POP_SCROLL_OFFSET: contenido desplazado 12 px en vertical.
 f.scrolls.push_back({7, 0, 12});
 const r::Matrix scrolled{1, 0, 0, 1, -0.0, -12};
 f.transforms.push_back({0, 0, scrolled, r::compose(scrolled, scale)});          // 2
 // PUSH_CLIP / POP_CLIP: recorte redondeado y, dentro, uno recto.
 f.clips.push_back({r::none, 0, {8, 8, 120, 72}, all(6), {16, 16, 240, 144}});   // 0
 f.clips.push_back({0, 0, {16, 16, 64, 40}, all(0), {32, 32, 128, 80}});         // 1

 f.stops = {{0, {1, 0, 0, 1}}, {0.5f, {0, 1, 0, 1}}, {1, {0, 0, 1, 0.5f}}};
 f.gradients.push_back({{8, 8, 120, 72}, 1, 0, 0, 3});
 f.images.push_back({{0x0123456789abcdefull, 0xfedcba9876543210ull}, 32, 16});
 f.fonts.push_back({{0x1111222233334444ull, 0x5555666677778888ull}, 0});
 f.glyphs = {{43, 0, 0}, {72, 9.5, 0}, {79, 17.25, 0}, {68, 21.0625, -0.5}};
 f.filter_steps = {{r::FilterKind::blur, 4}, {r::FilterKind::saturate, 1.25}};

 r::Paint gradient; gradient.kind = r::PaintKind::linear_gradient; gradient.gradient = 0;
 f.fills.push_back({{0, 0, 128, 80}, all(0), solid(0.1f, 0.2f, 0.3f, 1)});        // FILL_ROUNDED_RECT
 f.fills.push_back({{8, 8, 120, 72}, {{6, 6}, {6, 3}, {0, 0}, {2, 4}}, gradient}); // FILL_ROUNDED_RECT_GRADIENT
 f.fills.push_back({{116, 8, 120, 72}, all(0), solid(0, 0, 0, 0.25f)});          // DRAW_SCROLLBAR_CHROME: pista
 f.fills.push_back({{116, 20, 120, 40}, all(2), solid(0, 0, 0, 0.5f)});          // DRAW_SCROLLBAR_CHROME: pulgar
 f.shadows.push_back({{16, 16, 64, 40}, all(4), 0, 2, 6, 1, {0, 0, 0, 0.5f}, false}); // DRAW_BOX_SHADOW
 f.strokes.push_back({{16, 16, 64, 40}, all(4), 1.5, solid(1, 1, 1, 1)});         // STROKE_ROUNDED_RECT
 r::Borders b; b.outer = {70, 16, 110, 40}; b.inner = {72, 17, 107, 36};        // FILL_BORDER_SIDE x4, agrupados
 b.sides = {{{r::BorderStyle::solid, {1, 0, 0, 1}}, {r::BorderStyle::dashed, {0, 1, 0, 1}},
             {r::BorderStyle::double_line, {0, 0, 1, 1}}, {r::BorderStyle::none, {0, 0, 0, 0}}}};
 f.borders.push_back(b);
 f.image_draws.push_back({{70, 44, 102, 60}, {0, 0, 32, 16}, 0});                // DRAW_BACKGROUND_IMAGE
 f.backdrops.push_back({{8, 60, 60, 72}, all(3), 0, 2});                         // APPLY_BACKDROP_FILTER
 r::GlyphRun shadow; shadow.font = 0; shadow.size = 14; shadow.origin_x = 21; shadow.origin_y = 33;
 shadow.first_glyph = 0; shadow.glyph_count = 4; shadow.paint = solid(0, 0, 0, 0.5f); shadow.blur_radius = 2;
 r::GlyphRun text = shadow; text.origin_x = 20; text.origin_y = 32; text.paint = solid(1, 1, 1, 1); text.blur_radius = 0;
 r::GlyphRun fancy = text; fancy.origin_y = 56; fancy.paint = gradient;
 f.glyph_runs = {shadow, text, fancy};                                           // DRAW_TEXT_SHADOW, DRAW_TEXT, DRAW_TEXT_GRADIENT
 f.layers.push_back({1, {32, 32, 128, 80}});                                     // grupo de opacidad

 using K = r::OperationKind;
 f.operations = {
  op(K::fill, 0), op(K::fill, 1, 0, 0),
  op(K::box_shadow, 0, 0, 0), op(K::stroke, 0, 0, 0), op(K::borders, 0, 0, 0),
  op(K::image, 0, 2, 0, 0.75f), op(K::backdrop_filter, 0, 0, 0),
  op(K::begin_layer, 0, 0, 1, 0.5f),
  op(K::glyphs, 0, 0, 1), op(K::glyphs, 1, 0, 1), op(K::glyphs, 2, 1, 1),
  op(K::end_layer, r::none, 0, 1),
  op(K::fill, 2, 0, 0, 1, r::Role::scrollbar_track), op(K::fill, 3, 0, 0, 1, r::Role::scrollbar_thumb),
 };
 // BEGIN_PAINT_CHUNK / END_PAINT_CHUNK: un trozo que contiene a otro.
 f.chunks = {{100, 1, 11}, {101, 7, 5}};
 return f;
}

static void expect(const char* what, r::IssueCode code, const std::function<void(r::Frame&)>& change) {
 r::Frame f = sample(); change(f);
 const auto issue = r::validate(f);
 if(!issue || issue->code != code) {
  std::printf("FALLA mutación '%s': esperaba el código %d y obtuvo %d\n", what, int(code), issue ? int(issue->code) : 0);
  ++failures;
 }
}

int main(int argc, char** argv) {
 if(argc < 2) { std::printf("uso: %s <volcado-de-referencia> [--update]\n", argv[0]); return 2; }
 const bool update = argc > 2 && !std::strcmp(argv[2], "--update");
 const r::Frame f = sample();

 // 1. El cuadro de muestra es válido y su volcado es determinista.
 const auto issue = r::validate(f);
 if(issue) std::printf("el cuadro de muestra no valida: código %d en %s[%zu]\n", int(issue->code), issue->table, issue->index);
 CHECK(!issue);
 const std::string text = r::dump(f);
 CHECK(text == r::dump(sample()));
 CHECK(r::fingerprint(f) == r::fingerprint(sample()));

 // 2. El volcado coincide byte a byte con el guardado en el repositorio.
 if(update) { std::ofstream(argv[1], std::ios::binary) << text; std::printf("referencia actualizada: %s\n", argv[1]); }
 std::ifstream in(argv[1], std::ios::binary); std::stringstream stored; stored << in.rdbuf();
 CHECK(in.good() || in.eof());
 if(stored.str() != text) { std::printf("el volcado difiere de %s\n--- obtenido ---\n%s", argv[1], text.c_str()); ++failures; }

 // 3. El volcado distingue el cambio más pequeño posible de un campo.
 { r::Frame g = sample(); g.fills[1].rect.right = std::nextafter(g.fills[1].rect.right, 1e9); CHECK(r::dump(g) != text); CHECK(r::fingerprint(g) != r::fingerprint(f)); CHECK(!r::validate(g)); }
 { r::Frame g = sample(); g.stops[1].offset = std::nextafter(g.stops[1].offset, 1.0f); CHECK(r::dump(g) != text); }
 { r::Frame g = sample(); g.transforms[2].local.dx = 0.0; CHECK(r::dump(g) != text); } // -0 y +0 se distinguen

 // 4. Validación estructural: cada defecto se detecta con su código.
 using C = r::IssueCode;
 const float nan = std::nanf("");
 expect("versión", C::version, [](r::Frame& g) { g.version = 2; });
 expect("ancho cero", C::dimensions, [](r::Frame& g) { g.width = 0; });
 expect("alto fuera de límite", C::dimensions, [](r::Frame& g) { g.height = r::limits::max_dimension + 1; });
 expect("escala no finita", C::dimensions, [](r::Frame& g) { g.device_scale = INFINITY; });
 expect("demasiados nodos", C::limit, [](r::Frame& g) { g.clips.resize(r::limits::max_nodes + 1); });
 expect("sin raíz", C::root, [](r::Frame& g) { g.transforms.clear(); });
 expect("raíz con padre", C::root, [](r::Frame& g) { g.transforms[0].parent = 0; });
 expect("raíz incoherente", C::root, [](r::Frame& g) { g.transforms[0].device.dx = 1; });
 expect("padre posterior", C::order, [](r::Frame& g) { g.transforms[1].parent = 2; });
 expect("matriz no finita", C::number, [](r::Frame& g) { g.transforms[1].local.m11 = NAN; });
 expect("matriz acumulada falsa", C::matrix, [](r::Frame& g) { g.transforms[1].device.dx += 0.01; });
 expect("scroll inexistente", C::index, [](r::Frame& g) { g.transforms[2].scroll = 9; });
 expect("scroll que no es traslación", C::scroll, [](r::Frame& g) { g.transforms[2].local.m11 = 1.5; g.transforms[2].device = r::compose(g.transforms[2].local, g.transforms[0].device); });
 expect("scroll sin id", C::scroll, [](r::Frame& g) { g.scrolls[0].id = 0; });
 expect("recorte con padre posterior", C::order, [](r::Frame& g) { g.clips[0].parent = 1; });
 expect("recorte con transformación inexistente", C::index, [](r::Frame& g) { g.clips[1].transform = 3; });
 expect("recorte invertido", C::rect, [](r::Frame& g) { g.clips[0].rect.right = 0; });
 expect("recorte mayor que su padre", C::rect, [](r::Frame& g) { g.clips[1].device_bounds.right = 250; });
 expect("recorte fuera del cuadro", C::rect, [](r::Frame& g) { g.clips[0].device_bounds.bottom = 161; });
 expect("radio negativo", C::radii, [](r::Frame& g) { g.clips[0].radii.top_left.x = -1; });
 expect("parada fuera de rango", C::gradient, [](r::Frame& g) { g.stops[2].offset = 1.5f; });
 expect("paradas desordenadas", C::gradient, [](r::Frame& g) { g.stops[1].offset = 0.99f; g.stops[2].offset = 0.5f; });
 expect("degradado de una parada", C::gradient, [](r::Frame& g) { g.gradients[0].stop_count = 1; });
 expect("degradado sin dirección", C::gradient, [](r::Frame& g) { g.gradients[0].direction_x = 0; });
 expect("paradas fuera de la tabla", C::gradient, [](r::Frame& g) { g.gradients[0].first_stop = 2; });
 expect("imagen sin tamaño", C::image, [](r::Frame& g) { g.images[0].width = 0; });
 expect("origen fuera de la imagen", C::image, [](r::Frame& g) { g.image_draws[0].source.right = 33; });
 expect("imagen inexistente", C::index, [](r::Frame& g) { g.image_draws[0].image = 1; });
 expect("glifo no finito", C::glyphs, [](r::Frame& g) { g.glyphs[1].x = NAN; });
 expect("glifos fuera de la tabla", C::glyphs, [](r::Frame& g) { g.glyph_runs[1].glyph_count = 5; });
 expect("tamaño de fuente cero", C::glyphs, [](r::Frame& g) { g.glyph_runs[0].size = 0; });
 expect("fuente inexistente", C::index, [](r::Frame& g) { g.glyph_runs[2].font = 1; });
 expect("pintura con degradado inexistente", C::paint, [](r::Frame& g) { g.glyph_runs[2].paint.gradient = 4; });
 expect("color fuera de rango", C::paint, [](r::Frame& g) { g.fills[0].paint.color.a = 1.5f; });
 expect("color no finito", C::paint, [nan](r::Frame& g) { g.strokes[0].paint.color.r = nan; });
 expect("pintura sólida con degradado", C::paint, [](r::Frame& g) { g.fills[0].paint.gradient = 0; });
 expect("relleno invertido", C::rect, [](r::Frame& g) { g.fills[0].rect.bottom = -1; });
 expect("coordenada fuera de rango", C::rect, [](r::Frame& g) { g.fills[0].rect.right = 1e9; });
 expect("trazo sin grosor", C::stroke, [](r::Frame& g) { g.strokes[0].width = 0; });
 expect("borde interior fuera del exterior", C::borders, [](r::Frame& g) { g.borders[0].inner.right = 111; });
 expect("estilo de borde desconocido", C::borders, [](r::Frame& g) { g.borders[0].sides[1].style = r::BorderStyle(10); });
 expect("color de borde inválido", C::color, [](r::Frame& g) { g.borders[0].sides[0].color.g = -0.1f; });
 expect("sombra con desenfoque negativo", C::shadow, [](r::Frame& g) { g.shadows[0].blur_radius = -1; });
 expect("color de sombra inválido", C::color, [](r::Frame& g) { g.shadows[0].color.a = 2; });
 expect("filtro vacío", C::filter, [](r::Frame& g) { g.backdrops[0].step_count = 0; });
 expect("filtro fuera de la tabla", C::filter, [](r::Frame& g) { g.backdrops[0].first_step = 1; });
 expect("paso de filtro desconocido", C::filter, [](r::Frame& g) { g.filter_steps[0].kind = r::FilterKind(4); });
 expect("paso de filtro negativo", C::filter, [](r::Frame& g) { g.filter_steps[1].amount = -1; });
 expect("capa sin id", C::layer, [](r::Frame& g) { g.layers[0].id = 0; });
 expect("capa sin cerrar", C::layer, [](r::Frame& g) { g.operations.erase(g.operations.begin() + 11); g.chunks.clear(); });
 expect("cierre sin capa", C::layer, [](r::Frame& g) { g.operations.erase(g.operations.begin() + 7); g.chunks.clear(); });
 expect("cierre con carga", C::payload, [](r::Frame& g) { g.operations[11].payload = 0; });
 expect("carga fuera de la tabla", C::payload, [](r::Frame& g) { g.operations[3].payload = 1; });
 expect("tipo de operación desconocido", C::payload, [](r::Frame& g) { g.operations[0].kind = r::OperationKind(9); });
 expect("operación con transformación inexistente", C::index, [](r::Frame& g) { g.operations[0].transform = 3; });
 expect("operación con recorte inexistente", C::index, [](r::Frame& g) { g.operations[0].clip = 2; });
 expect("opacidad fuera de rango", C::opacity, [](r::Frame& g) { g.operations[5].opacity = 1.01f; });
 expect("papel de barra en algo que no es relleno", C::role, [](r::Frame& g) { g.operations[3].role = r::Role::scrollbar_thumb; });
 expect("trozo fuera de las operaciones", C::chunk, [](r::Frame& g) { g.chunks[0].operation_count = 14; });
 expect("trozos solapados a medias", C::chunk, [](r::Frame& g) { g.chunks[1] = {101, 7, 6}; });
 expect("trozos desordenados", C::chunk, [](r::Frame& g) { std::swap(g.chunks[0], g.chunks[1]); });
 expect("trozo interior antes que el exterior", C::chunk, [](r::Frame& g) { g.chunks = {{101, 7, 3}, {100, 7, 5}}; });
 { r::Frame g = sample(); g.chunks = {{1, 3, 0}, {2, 3, 4}, {3, 7, 0}}; CHECK(!r::validate(g)); } // trozos vacíos y hermanos

 // 5. Bytes por operación (métrica de T1.1).
 const std::size_t total = r::byte_size(f);
 std::printf("cabecera de operación: %zu bytes\n", sizeof(r::Operation));
 std::printf("cargas: fill %zu, stroke %zu, borders %zu, box_shadow %zu, image %zu, glyph_run %zu, backdrop %zu, layer %zu\n",
  sizeof(r::Fill), sizeof(r::Stroke), sizeof(r::Borders), sizeof(r::BoxShadow), sizeof(r::ImageDraw), sizeof(r::GlyphRun), sizeof(r::BackdropFilter), sizeof(r::Layer));
 std::printf("nodos: transform %zu, clip %zu, glyph %zu, stop %zu\n", sizeof(r::TransformNode), sizeof(r::ClipNode), sizeof(r::Glyph), sizeof(r::GradientStop));
 std::printf("cuadro de muestra: %zu operaciones, %zu bytes, %.1f bytes por operación, huella %016llx\n",
  f.operations.size(), total, double(total) / double(f.operations.size()), static_cast<unsigned long long>(r::fingerprint(f)));
 CHECK(sizeof(r::Operation) <= 24);

 if(failures) { std::printf("%d comprobaciones fallan\n", failures); return 1; }
 std::printf("cuadro resuelto: correcto\n");
 return 0;
}
