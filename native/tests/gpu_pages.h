// Páginas de aplicación para las pruebas de la superficie con GPU (T6.16):
// documento, estilos, layout y lista pública con el host de texto propio,
// solo con la ABI pública. Las usan aether.gpu-general (Linux, emulación) y
// gpu_surface_check (Windows, dispositivo real).
#ifndef AETHER_TESTS_GPU_PAGES_H
#define AETHER_TESTS_GPU_PAGES_H
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define GPU_PAGES_OK(x) do { if ((x) != AETHER_OK) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

namespace gpu_pages {

struct Scene {
  aether_doc_t doc{};
  aether_style_runtime_t runtime{};
  aether_style_map_t styles{};
  aether_layout_engine_t engine{};
  aether_layout_result_t layout{};
  aether_display_list_builder_t builder{};
  aether_display_list_t list{};
  ~Scene() {
    aether_display_list_destroy(list);
    aether_display_list_builder_destroy(builder);
    aether_layout_result_destroy(layout);
    aether_layout_destroy(engine);
    aether_style_map_destroy(styles);
    aether_style_runtime_destroy(runtime);
    aether_doc_destroy(doc);
  }
};

// El mismo recorrido que cualquier anfitrión: el motor mide con el host de
// texto y la ruta general pinta con él.
// images: almacén de imágenes de la página (background-image), o nulo.
inline void build(Scene& s, aether_text_host_t host, const char* html, const char* css, int w, int h,
                  aether_image_store_t images = nullptr) {
  GPU_PAGES_OK(aether_doc_create(&s.doc));
  GPU_PAGES_OK(aether_doc_parse_html(s.doc, html));
  aether_style_runtime_options_t options{};
  aether_style_environment_t env{float(w), float(h), 1, 16, 0, 0, 0};
  int64_t sheet = 0;
  aether_style_update_t* updates = nullptr;
  GPU_PAGES_OK(aether_style_runtime_create(&options, &env, nullptr, nullptr, &s.runtime));
  GPU_PAGES_OK(aether_style_runtime_add_stylesheet(s.runtime, "*{margin:0;padding:0;border:0;}html,body,div,p,span{display:block;}", 0, "reset", &sheet, nullptr));
  GPU_PAGES_OK(aether_style_runtime_add_stylesheet(s.runtime, css, 2, "consumer", &sheet, nullptr));
  const int32_t count = aether_style_runtime_resolve_subtree(s.runtime, aether_doc_get_document_element(s.doc), &updates);
  if (count < 0) std::exit(1);
  aether_style_updates_free(updates, count);
  GPU_PAGES_OK(aether_style_runtime_create_resolved_style_map(s.runtime, s.doc, &s.styles));
  GPU_PAGES_OK(aether_layout_create(aether_text_host_measure, host, &s.engine));
  aether_layout_set_contextual_text_measurer(s.engine, aether_text_host_measure_contextual, host);
  aether_layout_set_text_measure_options(s.engine, AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
  GPU_PAGES_OK(aether_layout_set_font_metrics(s.engine, aether_text_host_font_metrics, host));
  GPU_PAGES_OK(aether_layout_layout(s.engine, s.doc, s.styles, float(w), float(h), nullptr, nullptr, &s.layout));
  GPU_PAGES_OK(aether_display_list_builder_create(aether_text_host_measure, host, &s.builder));
  if (images) aether_display_list_builder_set_image_dimensions_callback(s.builder, aether_image_store_dimensions, images);
  aether_display_list_builder_set_contextual_text_measurer(s.builder, aether_text_host_measure_contextual, host);
  GPU_PAGES_OK(aether_display_list_build(s.builder, s.layout, nullptr, &s.list));
}

inline const char* cards_html =
    "<html><body><div class='app'><div class='bar'>Panel de control</div>"
    "<div class='grid'>"
    "<div class='card'><div class='head'>Ventas</div><p class='big'>12.480</p><p>Este mes, un 8 % más que el anterior.</p></div>"
    "<div class='card'><div class='head'>Pedidos</div><p class='big'>311</p><p>Pendientes de envío: 14.</p></div>"
    "<div class='card'><div class='head'>Clientes</div><p class='big'>2.054</p><p>Nuevos esta semana: 37.</p></div>"
    "</div></div></body></html>";
inline const char* cards_css =
    "html{font-family:sans-serif;font-size:14px;line-height:20px;color:#1f2933}"
    "body{background-color:#eef1f5}"
    ".bar{height:40px;padding-left:16px;line-height:40px;font-weight:700;color:#ffffff;"
    "background-image:linear-gradient(in srgb 90deg, #3056d3, #6a3fd0)}"
    ".grid{display:flex;padding:16px}"
    ".card{width:180px;margin-right:12px;padding:12px;background-color:#ffffff;border:1px solid #d5dbe3;"
    "box-shadow:0 2px 6px rgba(0,0,0,0.18)}"
    ".head{height:24px;line-height:24px;padding-left:8px;border-radius:6px;font-weight:700;color:#ffffff;"
    "background-image:linear-gradient(in srgb 90deg, #1d8f6e, #2bb3a3)}"
    ".big{font-size:24px;line-height:32px;font-weight:700}";

inline const char* form_html =
    "<html><body><div class='form'><p class='title'>Iniciar sesión</p>"
    "<p>Correo electrónico</p><div class='input'>ana@ejemplo.com</div>"
    "<p>Contraseña</p><div class='input'>••••••••</div>"
    "<div class='row'><div class='button'>Entrar</div><div class='link'>¿Olvidaste la contraseña?</div></div>"
    "</div></body></html>";
inline const char* form_css =
    "html{font-family:sans-serif;font-size:15px;line-height:22px;color:#222}"
    "body{background-color:#fafafa;padding:20px}"
    ".form{width:320px;padding:20px;background-color:#fff;border:1px solid #ccc;border-radius:12px}"
    ".title{font-size:20px;line-height:28px;font-weight:700;margin-bottom:8px}"
    ".input{height:32px;line-height:32px;padding-left:8px;margin-bottom:10px;border:1px solid #8a8f98;border-radius:4px;background-color:#ffffff}"
    ".row{display:flex;margin-top:6px}"
    ".button{width:90px;height:34px;line-height:34px;padding-left:22px;border-radius:17px;color:#fff;font-weight:700;"
    "background-color:#2463eb;border:2px solid #1a4fc0}"
    ".link{margin-left:16px;line-height:34px;color:#2463eb}";

inline const char* borders_html =
    "<html><body><div class='list'>"
    "<div class='item a'>Discontinuo</div><div class='item b'>Punteado</div>"
    "<div class='item c'>Doble</div><div class='item d'>Surco y relieve</div>"
    "<div class='clip'><div class='inner'>Contenido recortado por un radio de 14 px</div></div>"
    "</div></body></html>";
inline const char* borders_css =
    "html{font-family:sans-serif;font-size:13px;line-height:18px;color:#333}"
    "body{background-color:#ffffff;padding:12px}"
    ".item{width:240px;height:30px;line-height:30px;padding-left:10px;margin-bottom:8px;background-color:#f3f6fb}"
    ".a{border:2px dashed #e0533d}.b{border:3px dotted #2b7bd6;border-radius:8px}"
    ".c{border:6px double #3a9b57}.d{border-top:6px groove #8a6fd1;border-bottom:6px ridge #d19a2a}"
    ".clip{width:260px;height:60px;overflow:hidden;border-radius:14px;background-color:#20232a}"
    ".inner{width:400px;height:90px;padding:10px;color:#fff;"
    "background-image:linear-gradient(in srgb 37deg, #ff6a3d, #5b2bd6)}";

inline const char* rounded_shadow_html =
    "<html><body><div class='box'>Sombra con radio</div><div class='pill'>Otra</div></body></html>";
inline const char* rounded_shadow_css =
    "html{font-family:sans-serif;font-size:14px;line-height:20px}"
    "body{background-color:#fff;padding:30px}"
    ".box{width:160px;height:60px;border-radius:12px;background-color:#fff;box-shadow:0 4px 12px rgba(0,0,0,0.3)}"
    ".pill{width:90px;height:24px;margin-top:16px;border-radius:12px 4px;background-color:#e8eefc;"
    "box-shadow:2px 3px 0 1px rgba(40,60,160,0.5)}";

// Lo que la GPU aún no pinta y la CPU sí: una sombra con radio dentro de un
// recorte con radio (overflow:hidden con border-radius). Ese cuadro va por la CPU.
// Lo que la GPU no pinta: una imagen más ancha que una página del atlas de
// imágenes (4096 px frente a 2048), dibujada a su tamaño; la pinta la CPU.
inline const char* wide_source = "franja.png";
inline const char* fallback_html = "<html><body><div class='strip'></div><p>Imagen demasiado ancha</p></body></html>";
inline const char* fallback_css =
    "html{font-family:sans-serif;font-size:14px;line-height:20px}"
    "body{background-color:#fff;padding:20px}"
    ".strip{width:4096px;height:4px;background-image:url('franja.png');background-repeat:no-repeat}";
inline constexpr int wide_width = 4096, wide_height = 4;

// T4.5 y T4.8: títulos con degradado (background-clip: text), sombras de texto
// con desenfoque, los dos juntos, girados y bajo un recorte con radio.
inline const char* text_effects_html =
    "<html><body><p class='hero'>Render propio</p><p class='sub'>Texto con degradado y sombra difusa</p>"
    "<div class='night'><p class='glow'>Resplandor</p><p class='soft'>Sombra suave de 24 px</p></div>"
    "<p class='turn'>Girado seis grados</p></body></html>";
inline const char* text_effects_css =
    "html{font-family:sans-serif;font-size:15px;line-height:22px;color:#1f2933}"
    "body{background-color:#f7f8fb;padding:16px}"
    ".hero{font-size:40px;line-height:50px;font-weight:700;background:linear-gradient(in srgb 80deg, #ff3d00, #ffb300 45%, #5b2bd6);"
    "background-clip:text;color:transparent;text-shadow:0 3px 8px rgba(30,20,90,0.45)}"
    ".sub{font-size:18px;line-height:26px;background:linear-gradient(in srgb 180deg, #0b7285, #1864ab 50%, #c2255c 50%);background-clip:text;color:transparent}"
    ".night{margin-top:10px;width:330px;height:88px;padding:10px;overflow:hidden;border-radius:16px;background-color:#12141c;color:#ffffff}"
    ".glow{font-size:26px;line-height:36px;font-weight:700;text-shadow:0 0 4px #ffffff,0 0 12px #37b5ff,0 0 30px #7a2bd6}"
    ".soft{font-size:18px;line-height:28px;text-shadow:0 6px 24px #ff3d7f}"
    ".turn{width:220px;margin-top:22px;font-size:20px;line-height:28px;background:linear-gradient(in srgb 90deg, #2b8a3e, #e8590c);background-clip:text;"
    "color:transparent;text-shadow:1px 2px 5px rgba(0,0,0,0.5);transform:rotate(6deg)}";

// Letras de mas de 128 px, por baldosas: lisa, en negrita con sombra difusa y
// con degradado, cortadas por la ventana.
inline const char* large_text_html = "<html><body><p class='a'>R&amp;8</p><p class='b'>Sg</p><p class='c'>@Ñ</p></body></html>";
inline const char* large_text_css =
    "html{font-family:sans-serif;color:#102040}"
    "body{background-color:#ffffff}"
    ".a{font-size:150px;line-height:160px;margin-left:-20px;white-space:nowrap}"
    ".b{font-size:210px;line-height:170px;font-weight:700;color:#c2255c;text-shadow:4px 8px 18px rgba(20,20,60,0.6)}"
    ".c{font-size:260px;line-height:220px;white-space:nowrap;background:linear-gradient(in srgb 70deg, #ff3d00, #5b2bd6);background-clip:text;color:transparent}";

// Tarjeta girada (T4.1): la ruta general pinta el ámbito en una capa en la CPU
// y deja en el cuadro su imagen remuestreada, que dibuja la GPU (T6.8).
inline const char* rotated_html =
    "<html><body><div class='card'><div class='title'>Tarjeta girada</div><div class='text'>Texto dentro de un giro</div></div>"
    "</body></html>";
inline const char* rotated_css =
    "html{font-family:sans-serif;font-size:14px;line-height:20px}"
    "body{background-color:#f4f6fa;padding:30px}"
    ".card{width:180px;height:80px;padding:12px;border-radius:10px;background-color:#fff;border:1px solid #d0d6e2;"
    "transform:rotate(8deg)}"
    ".title{font-weight:700;color:#1a2440}.text{color:#4a5468}";

// Sombra con más desenfoque del que pinta nadie (80 px, tope 64), como la del
// reproductor de música de los ejemplos: en estricto rechaza el cuadro; con
// AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE se omite y el resto se pinta.
inline const char* wide_blur_html =
    "<html><body><div class='card'>Sombra muy difusa</div><p>El resto del cuadro</p></body></html>";
inline const char* wide_blur_css =
    "html{font-family:sans-serif;font-size:14px;line-height:20px}"
    "body{background-color:#f4f6fa;padding:20px}"
    ".card{width:160px;height:60px;border-radius:12px;background-color:#fff;box-shadow:0 25px 80px -12px rgba(0,0,0,0.25)}";

// Varios ámbitos afines (T6.10): giros exactos y no exactos, sesgo, escala por
// eje y un giro dentro de un recorte con radio y con opacidad.
inline const char* affine_html =
    "<html><body><div class='row'><div class='c r8'>Giro de 8 grados</div><div class='c r90'>Giro de 90</div>"
    "<div class='c sk'>Sesgo</div></div><div class='row'><div class='c sc'>Escala por eje</div>"
    "<div class='clip'><div class='c r20'>Dentro de un recorte</div></div></div></body></html>";
inline const char* affine_css =
    "html{font-family:sans-serif;font-size:13px;line-height:18px}"
    "body{background-color:#f4f6fa;padding:24px}"
    ".row{display:flex;gap:40px;margin-bottom:50px}"
    ".c{width:120px;height:56px;padding:8px;border-radius:10px;background-color:#fff;border:1px solid #c8d0e0;color:#1a2440;"
    "box-shadow:0 2px 6px rgba(0,0,0,0.2)}"
    ".r8{transform:rotate(8deg)}.r90{transform:rotate(90deg)}.sk{transform:skewX(14deg)}.sc{transform:scale(1.3,0.8)}"
    ".clip{width:170px;height:90px;border-radius:18px;overflow:hidden;background-color:#dfe6f2;opacity:0.8}"
    ".r20{transform:rotate(-20deg);margin:14px}";

// Panel de 700x440 px CSS con 12 tarjetas, girado (T6.10, medida de los giros):
// rotated_panel_alt_css lo gira un grado más, para un cuadro distinto cada vez.
inline std::string rotated_panel_html() {
  std::string html = "<html><body><div class='panel'>";
  for (int i = 0; i < 12; ++i)
    html += "<div class='card'><div class='head'>Indicador " + std::to_string(i + 1) + "</div><p>Valor " + std::to_string(500 + 13 * i) + "</p></div>";
  return html + "</div></body></html>";
}
inline const char* rotated_panel_css =
    "html{font-family:sans-serif;font-size:13px;line-height:18px}"
    "body{background-color:#eef1f6;padding:120px 160px}"
    ".panel{width:700px;height:440px;display:flex;flex-wrap:wrap;gap:12px;padding:12px;background-color:#fff;border-radius:14px;"
    "box-shadow:0 4px 14px rgba(0,0,0,0.18);transform:rotate(8deg)}"
    ".card{width:208px;height:120px;padding:10px;border-radius:10px;background-color:#f6f8fc;border:1px solid #d5dbe6}"
    ".head{font-weight:700;color:#1a2440}";
inline const char* rotated_panel_alt_css = ".panel{transform:rotate(9deg)}";

// T4.9 y T6.11: filtros de fondo. Una barra y un diálogo de cristal sobre texto y
// tarjetas, uno de ellos con opacidad (su fondo es lo de debajo de su grupo), y
// un velo que cubre la página.
inline const char* glass_html =
    "<html><body><div class='bar'>Cristal</div><p>Texto que queda detrás de los paneles, con letras y franjas.</p>"
    "<div class='row'><div class='a'></div><div class='b'></div><div class='c'></div></div>"
    "<div class='veil'></div><div class='pill'>Barra</div><div class='panel'>Diálogo<br>de cristal</div><div class='faded'>Con opacidad</div></body></html>";
inline const char* glass_css =
    "html{font-family:sans-serif;font-size:14px;line-height:20px;color:#111827}"
    "body{background-color:#f8fafc;padding:12px}"
    ".bar{height:30px;line-height:30px;padding-left:8px;font-weight:700;color:#fff;background-image:linear-gradient(in srgb 90deg, #3056d3, #d04a6a)}"
    ".row{display:flex;margin-top:10px}.a{width:110px;height:150px;background-color:#f97316}"
    ".b{width:110px;height:150px;margin-left:12px;border-radius:20px;background-color:#0ea5e9}"
    ".c{width:110px;height:150px;margin-left:12px;background-color:#16a34a}"
    ".veil{position:absolute;left:0;top:200px;width:420px;height:100px;backdrop-filter:blur(3px)}"
    ".pill{position:absolute;left:40px;top:26px;width:180px;height:40px;line-height:40px;padding-left:16px;border-radius:20px;"
    "backdrop-filter:blur(12px);background-color:rgba(255,255,255,0.4)}"
    ".panel{position:absolute;left:70px;top:90px;width:170px;height:110px;padding:14px;border-radius:16px;font-weight:700;"
    "backdrop-filter:blur(20px);background-color:rgba(255,255,255,0.55);border:1px solid rgba(255,255,255,0.8);box-shadow:0 8px 24px rgba(0,0,0,0.3)}"
    ".faded{position:absolute;left:260px;top:120px;width:120px;height:60px;padding:10px;border-radius:10px;opacity:0.7;"
    "backdrop-filter:blur(8px);background-color:rgba(20,30,60,0.35);color:#fff}";

struct Page { const char* name; const char* html; const char* css; int w, h; };
inline const Page pages[] = {
    {"tarjetas", cards_html, cards_css, 640, 240},
    {"formulario", form_html, form_css, 400, 340},
    {"bordes y recortes", borders_html, borders_css, 320, 300},
    {"sombras con radio", rounded_shadow_html, rounded_shadow_css, 260, 180},
    {"filtros de fondo", glass_html, glass_css, 420, 300},
    {"efectos de texto", text_effects_html, text_effects_css, 380, 300},
    {"letras grandes", large_text_html, large_text_css, 420, 500},
};

// Página grande para medir: un panel de 1920x1080 px CSS con 40 tarjetas como
// las de `cards_html` (cabecera en degradado, borde, sombra, texto), con
// esquinas de 8 px y su sombra con radio.
inline std::string big_cards_html() {
  std::string html = "<html><body><div class='app'><div class='bar'>Panel de control</div><div class='grid'>";
  for (int i = 0; i < 40; ++i)
    html += "<div class='card'><div class='head'>Indicador " + std::to_string(i + 1) +
            "</div><p class='big'>" + std::to_string(1000 + 37 * i) + "</p><p>Variación semanal y detalle del periodo.</p></div>";
  return html + "</div></div></body></html>";
}
inline const char* big_cards_css =
    "html{font-family:sans-serif;font-size:14px;line-height:20px;color:#1f2933}"
    "body{background-color:#eef1f5}"
    ".bar{height:40px;padding-left:16px;line-height:40px;font-weight:700;color:#ffffff;"
    "background-image:linear-gradient(in srgb 90deg, #3056d3, #6a3fd0)}"
    ".grid{display:flex;flex-wrap:wrap;padding:16px}"
    ".card{width:200px;height:200px;margin-right:16px;margin-bottom:16px;padding:12px;background-color:#ffffff;border:1px solid #d5dbe3;"
    "border-radius:8px;box-shadow:0 2px 6px rgba(0,0,0,0.18)}"
    ".head{height:24px;line-height:24px;padding-left:8px;border-radius:6px;font-weight:700;color:#ffffff;"
    "background-image:linear-gradient(in srgb 90deg, #1d8f6e, #2bb3a3)}"
    ".big{font-size:24px;line-height:32px;font-weight:700}";

// T6.11: el panel grande con una barra de cristal, y con un velo desenfocado que
// lo cubre entero y un diálogo de cristal encima (lo más caro habitual).
inline std::string with_overlay(std::string html, const char* overlay) {
  const std::string end = "</body></html>";
  return html.substr(0, html.size() - end.size()) + overlay + end;
}
inline const char* glass_bar_html = "<div class='glass'>Barra de cristal</div>";
inline const char* glass_dialog_html = "<div class='scrim'></div><div class='dialog'>Diálogo de cristal</div>";
inline std::string glass_big_css() {
  return std::string(big_cards_css) +
         ".glass{position:absolute;left:0;top:30px;width:1920px;height:56px;line-height:56px;padding-left:20px;font-weight:700;"
         "backdrop-filter:blur(20px);background-color:rgba(255,255,255,0.6)}"
         ".scrim{position:absolute;left:0;top:0;width:1920px;height:1080px;backdrop-filter:blur(8px);background-color:rgba(15,23,42,0.35)}"
         ".dialog{position:absolute;left:680px;top:360px;width:560px;height:320px;padding:24px;border-radius:16px;font-weight:700;"
         "backdrop-filter:blur(24px);background-color:rgba(255,255,255,0.7)}";
}

// T4.5 y T4.8: el panel grande con la cifra de cada tarjeta en degradado y con
// sombra difusa, y el título de cada cabecera con sombra difusa.
inline std::string effects_cards_css() {
  return std::string(big_cards_css) +
         ".big{background:linear-gradient(in srgb 90deg, #e8590c, #5b2bd6);background-clip:text;color:transparent;text-shadow:0 2px 6px rgba(40,20,90,0.4)}"
         ".head{text-shadow:0 1px 4px rgba(0,0,0,0.6)}";
}

// T6.8: el panel grande con una miniatura en cada tarjeta, una imagen de
// 32x24 px que background-size:cover escala a 48x36 px CSS (a escala 2, 96x72).
inline const char* thumb_source = "miniatura.png";
inline std::string thumb_cards_html() {
  std::string html = "<html><body><div class='app'><div class='bar'>Panel de control</div><div class='grid'>";
  for (int i = 0; i < 40; ++i)
    html += "<div class='card'><div class='head'>Indicador " + std::to_string(i + 1) + "</div><p class='big'>" + std::to_string(1000 + 37 * i) +
            "</p><div class='thumb'></div><p>Variación semanal.</p></div>";
  return html + "</div></div></body></html>";
}
inline std::string thumb_cards_css() {
  return std::string(big_cards_css) +
         ".thumb{width:48px;height:36px;margin-top:4px;background-image:url('miniatura.png');background-size:cover;background-repeat:no-repeat}";
}
// Añade la franja de 4096x4 px (gris opaco con rayas) al almacén.
inline void add_wide(aether_image_store_t store) {
  std::vector<uint8_t> px(std::size_t(wide_width) * wide_height * 4);
  for (std::size_t i = 0; i < px.size(); i += 4) {
    const uint8_t v = uint8_t((i / 4) % 7 * 30);
    px[i] = px[i + 1] = px[i + 2] = v;
    px[i + 3] = 255;
  }
  GPU_PAGES_OK(aether_image_store_add_pixels(store, wide_source, wide_width, wide_height, px.data(), std::size_t(wide_width) * 4));
}
// Añade la miniatura (BGRA8 premultiplicado, color y alfa que cambian por
// texel) al almacén.
inline void add_thumb(aether_image_store_t store) {
  const int w = 32, h = 24;
  std::vector<uint8_t> px(std::size_t(w) * h * 4);
  uint32_t seed = 7;
  for (std::size_t i = 0; i < px.size(); i += 4) {
    seed = seed * 1664525u + 1013904223u;
    const unsigned a = (seed >> 8) % 4 == 0 ? 255u : 60u + (seed >> 12) % 196u;
    for (int c = 0; c < 3; ++c) {
      seed = seed * 1664525u + 1013904223u;
      px[i + std::size_t(c)] = uint8_t((seed >> 8) % (a + 1));
    }
    px[i + 3] = uint8_t(a);
  }
  GPU_PAGES_OK(aether_image_store_add_pixels(store, thumb_source, w, h, px.data(), std::size_t(w) * 4));
}

// ---- Repintado parcial (T6.17) --------------------------------------------
inline std::string replaced(std::string text, const std::string& from, const std::string& to, int times = 1) {
  std::size_t at = 0;
  for (int i = 0; i < times && (at = text.find(from, at)) != std::string::npos; ++i, at += to.size()) text.replace(at, from.size(), to);
  return text;
}

// Una página y tres versiones de ella: con otra cifra en la primera tarjeta,
// con otro color en unas cuantas tarjetas y con otro fondo.
struct Variants {
  static constexpr int count = 4;
  Scene scenes[count];
  Variants(aether_text_host_t host, const std::string& html, const std::string& css, int w, int h, const char* number, const char* other, int cards) {
    const std::string marked = css + ".x{background-color:#fff4d6}";
    build(scenes[0], host, html.c_str(), marked.c_str(), w, h);
    build(scenes[1], host, replaced(html, number, other).c_str(), marked.c_str(), w, h);
    build(scenes[2], host, replaced(html, "class='card'", "class='card x'", cards).c_str(), marked.c_str(), w, h);
    build(scenes[3], host, html.c_str(), (marked + "body{background-color:#dfe6ee}").c_str(), w, h);
  }
};

}  // namespace gpu_pages
#endif
