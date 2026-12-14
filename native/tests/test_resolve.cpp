// T1.2, paso 1: resolvedor. Prepara a mano un cuadro con todos los comandos
// del modelo de preparación, lo resuelve y comprueba el resultado campo a
// campo, su validez y su volcado contra el guardado en el repositorio.
//
// Uso: test_resolve <volcado-de-referencia> [--update]
#include "rendering/resolved/resolve.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace p = aether::rendering::preparation;
namespace r = aether::rendering::resolved;
namespace t = aether::rendering::text;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { std::printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while(0)

static p::Radii radii(float v) { return {v, v, v, v, v, v, v, v}; }

static std::vector<p::Command> scene(bool with_native) {
 auto font = std::make_shared<const t::FontInstance>(std::vector<std::uint8_t>{1, 2, 3, 4}, "prueba", 0u, 16 * 64, 0u);
 // Tres glifos: avances de 8, 7,5 y 6 px; el segundo sube medio píxel.
 std::vector<t::Glyph> glyphs{{43, 0, 8 * 64, 0, 0, 0}, {72, 1, 480, 0, 0, 32}, {79, 2, 6 * 64, 0, 16, 0}};
 auto run = std::make_shared<const t::ShapedRun>(font, "Hol", glyphs, aether_text_metrics_t{22, 20, 15});
 auto image = std::make_shared<p::DecodedImage>();
 image->width = 2; image->height = 2; image->pixels = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 9, 9, 9, 9};

 p::LinearGradientFill gradient;
 gradient.rect = {10, 10, 100, 40}; gradient.gradient_rect = {10, 10, 100, 40}; gradient.direction_x = 1; gradient.opacity = 0.5f;
 gradient.stops = {{0, {1, 0, 0, 1}}, {1, {0, 0, 1, 1}}};
 p::BorderGroup borders; borders.outer = {10, 60, 80, 30}; borders.inner = {12, 61, 76, 27};
 borders.sides[0] = {true, AETHER_BORDER_STYLE_SOLID, {1, 0, 0, 1}};
 borders.sides[3] = {true, AETHER_BORDER_STYLE_DASHED, {0, 1, 0, 1}};
 p::BoxShadow shadow; shadow.rect = {100, 60, 40, 20}; shadow.shadow.offset_y = 2; shadow.shadow.blur_radius = 4; shadow.shadow.color = {0, 0, 0, 0.5f};
 p::Image picture; picture.destination = {150, 60, 20, 20}; picture.source = {0, 0, 2, 2}; picture.opacity = 0.75f; picture.image = image;
 p::Text text; text.text = "Hol"; text.rect = {20, 100, 22, 20}; text.font_family = "x"; text.font_size = 16; text.font_weight = 400; text.color = {1, 1, 1, 1};
 p::TextShadow text_shadow; text_shadow.text = "Hol"; text_shadow.rect = text.rect; text_shadow.font_family = "x"; text_shadow.font_size = 16; text_shadow.font_weight = 400;
 text_shadow.shadow.offset_x = 1; text_shadow.shadow.offset_y = 2; text_shadow.shadow.color = {0, 0, 0, 0.5f};
 if(with_native) { text.native = p::NativeText{run, 115}; text_shadow.native = p::NativeText{run, 115}; }

 return {
  p::Fill{{0, 0, 200, 150}, radii(0), {0.1f, 0.2f, 0.3f, 1}},                 // 0
  p::BeginChunk{7},                                                          // 1
  p::PushClip{{5, 5, 190, 140}, radii(6)},                                   // 2
  gradient,                                                                  // 3
  p::Stroke{{10, 10, 100, 40}, radii(0), 2, {1, 1, 1, 1}},                    // 4
  p::Stroke{{10, 10, 100, 40}, radii(0), 0, {1, 1, 1, 1}},                    // 5: sin grosor: no pinta, pero conserva su operación
  p::PushTransform{{1, 0, 0, 1, 3, 4.5f}},                                   // 6
  borders,                                                                   // 7
  shadow,                                                                    // 8
  p::PushScroll{9, 0, 12.25},                                                // 9
  p::PushClip{{0, 50, 180, 60}, radii(0)},                                   // 10
  picture,                                                                   // 11
  picture,                                                                   // 12: misma imagen, un solo recurso
  p::PopClip{},                                                              // 13
  p::PopScroll{},                                                            // 14
  p::PopTransform{},                                                         // 15
  p::BeginOpacity{1, 0, 0.5f},                                               // 16
  text_shadow,                                                               // 17
  text,                                                                      // 18
  p::EndOpacity{1},                                                          // 19
  p::PopClip{},                                                              // 20
  p::EndChunk{7},                                                            // 21
 };
}

static p::PrepareResult prepared(bool with_native) {
 p::Snapshot snapshot; snapshot.commands = scene(with_native);
 return p::prepare(snapshot);
}

int main(int argc, char** argv) {
 if(argc < 2) { std::printf("uso: %s <volcado-de-referencia> [--update]\n", argv[0]); return 2; }
 const bool update = argc > 2 && !std::strcmp(argv[2], "--update");
 using K = r::OperationKind;

 auto input = prepared(true);
 if(const auto* error = std::get_if<p::Error>(&input)) { std::printf("la preparación rechaza la escena: código %d, comando %d\n", int(error->code), error->index ? int(*error->index) : -1); return 1; }
 const auto& frame_in = std::get<p::PreparedFrame>(input);
 const auto result = r::resolve(frame_in, 200, 150, 1.0);
 if(const auto* failure = std::get_if<r::ResolveFailure>(&result)) { std::printf("no se resuelve: código %d, evento %zu\n", int(failure->code), failure->source); return 1; }
 const auto& f = std::get<r::Frame>(result);

 // 1. Es válido y se resuelve igual dos veces.
 const auto issue = r::validate(f);
 if(issue) std::printf("no valida: código %d en %s[%zu]\n", int(issue->code), issue->table, issue->index);
 CHECK(!issue);
 const std::string text = r::dump(f);
 { auto again = prepared(true); const auto second = r::resolve(std::get<p::PreparedFrame>(again), 200, 150, 1.0);
   CHECK(std::holds_alternative<r::Frame>(second) && r::dump(std::get<r::Frame>(second)) == text); }

 // 2. Operaciones en orden de pintado, con el comando que produjo cada una.
 const K kinds[] = {K::fill, K::fill, K::stroke, K::stroke, K::borders, K::box_shadow, K::image, K::image, K::begin_layer, K::glyphs, K::glyphs, K::end_layer};
 const std::uint32_t sources[] = {0, 3, 4, 5, 7, 8, 11, 12, 16, 17, 18, 19};
 CHECK(f.operations.size() == 12);
 for(std::size_t i = 0; i < f.operations.size() && i < 12; ++i) { CHECK(f.operations[i].kind == kinds[i]); CHECK(f.operations[i].source == sources[i]); }

 // 3. Transformaciones: raíz, traslación (3, 4,5) y scroll (0, 12,25) dentro de ella.
 CHECK(f.transforms.size() == 3 && f.scrolls.size() == 1);
 if(f.transforms.size() == 3 && f.scrolls.size() == 1) {
  CHECK(f.transforms[1].parent == 0 && f.transforms[1].scroll == r::none);
  CHECK(f.transforms[1].device.dx == 3 && f.transforms[1].device.dy == 4.5);
  CHECK(f.transforms[2].parent == 1 && f.transforms[2].scroll == 0);
  CHECK(f.scrolls[0].id == 9 && f.scrolls[0].y == 12.25);
  CHECK(f.transforms[2].local.dy == -12.25 && f.transforms[2].device.dx == 3 && f.transforms[2].device.dy == -7.75);
 }
 CHECK(f.operations[0].transform == 0 && f.operations[0].clip == r::none);
 CHECK(f.operations[4].transform == 1 && f.operations[6].transform == 2 && f.operations[9].transform == 0);

 // 4. Recortes: el redondeado y, dentro del scroll, uno recto ya en píxeles.
 CHECK(f.clips.size() == 2);
 if(f.clips.size() == 2) {
  CHECK(f.clips[0].parent == r::none && f.clips[0].radii.top_left.x == 6);
  CHECK(f.clips[0].device_bounds.left == 5 && f.clips[0].device_bounds.right == 195 && f.clips[0].device_bounds.bottom == 145);
  CHECK(f.clips[1].parent == 0 && f.clips[1].transform == 2);
  CHECK(f.clips[1].device_bounds.left == 5 && f.clips[1].device_bounds.top == 42.25 && f.clips[1].device_bounds.right == 183 && f.clips[1].device_bounds.bottom == 102.25);
  CHECK(f.operations[1].clip == 0 && f.operations[6].clip == 1 && f.operations[9].clip == 0);
 }

 // 5. Pintura, trazo sin grosor omitido, bordes y sombra.
 CHECK(f.fills.size() == 2 && f.gradients.size() == 1 && f.stops.size() == 2);
 CHECK(f.fills[1].paint.kind == r::PaintKind::linear_gradient && f.operations[1].opacity == 0.5f);
 CHECK(f.strokes.size() == 2 && f.strokes[0].width == 2 && f.strokes[1].width == 0); // el trazo sin grosor conserva su operación
 CHECK(f.borders.size() == 1 && f.borders[0].sides[0].style == r::BorderStyle::solid && f.borders[0].sides[1].style == r::BorderStyle::none && f.borders[0].sides[3].style == r::BorderStyle::dashed);
 CHECK(f.shadows.size() == 1 && f.shadows[0].blur_radius == 4 && f.shadows[0].offset_y == 2 && !f.shadows[0].inset);

 // 6. Recursos por identidad: dos usos de la misma imagen, una sola entrada.
 CHECK(f.images.size() == 1 && f.image_draws.size() == 2 && f.image_draws[0].image == 0 && f.image_draws[1].image == 0);
 CHECK(f.images[0].width == 2 && f.images[0].height == 2 && (f.images[0].id.high || f.images[0].id.low));
 CHECK(f.operations[6].opacity == 0.75f);

 // 7. Texto: la sombra comparte los glifos del texto y solo cambia el origen.
 CHECK(f.fonts.size() == 1 && f.glyphs.size() == 3 && f.glyph_runs.size() == 2);
 if(f.glyphs.size() == 3 && f.glyph_runs.size() == 2) {
  CHECK(f.glyphs[0].id == 43 && f.glyphs[0].x == 0 && f.glyphs[0].y == 0);
  CHECK(f.glyphs[1].id == 72 && f.glyphs[1].x == 8 && f.glyphs[1].y == -0.5);
  CHECK(f.glyphs[2].id == 79 && f.glyphs[2].x == 15.75 && f.glyphs[2].y == 0);
  CHECK(f.glyph_runs[0].first_glyph == 0 && f.glyph_runs[1].first_glyph == 0 && f.glyph_runs[0].glyph_count == 3);
  CHECK(f.glyph_runs[0].origin_x == 21 && f.glyph_runs[0].origin_y == 117 && f.glyph_runs[1].origin_x == 20 && f.glyph_runs[1].origin_y == 115);
  CHECK(f.glyph_runs[0].size == 16 && f.glyph_runs[0].paint.color.a == 0.5f && f.glyph_runs[1].paint.color.a == 1);
 }

 // Cada nodo recuerda el evento que lo abrió.
 CHECK(f.transforms[1].source == 6 && f.transforms[2].source == 9 && f.clips[0].source == 2 && f.clips[1].source == 10);

 // 8. Capa y trozo.
 CHECK(f.layers.size() == 1 && f.layers[0].id == 1 && f.operations[8].opacity == 0.5f);
 CHECK(f.chunks.size() == 1 && f.chunks[0].id == 7 && f.chunks[0].first_operation == 1 && f.chunks[0].operation_count == 11);

 // 9. Volcado contra el guardado.
 if(update) { std::ofstream(argv[1], std::ios::binary) << text; std::printf("referencia actualizada: %s\n", argv[1]); }
 std::ifstream in(argv[1], std::ios::binary); std::stringstream stored; stored << in.rdbuf();
 if(stored.str() != text) { std::printf("el volcado difiere de %s\n--- obtenido ---\n%s", argv[1], text.c_str()); ++failures; }

 // 10. Texto sin conformar: falla con su motivo y el evento, no lo omite.
 { auto raw = prepared(false);
   if(const auto* frame = std::get_if<p::PreparedFrame>(&raw)) {
    const auto failed = r::resolve(*frame, 200, 150, 1.0);
    const auto* failure = std::get_if<r::ResolveFailure>(&failed);
    CHECK(failure && failure->code == r::ResolveError::text_not_resolved);
    if(failure) CHECK(frame->events()[failure->source].command.index() == p::Command{p::TextShadow{}}.index());
   } else std::printf("nota: la preparación ya rechaza el texto sin conformar\n"); }

 std::printf("cuadro resuelto desde la preparación: %zu operaciones, %zu bytes\n", f.operations.size(), r::byte_size(f));
 if(failures) { std::printf("%d comprobaciones fallan\n", failures); return 1; }
 std::printf("resolvedor: correcto\n");
 return 0;
}
