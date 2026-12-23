#pragma once
// Host de texto propio de la ruta general (render propio).
// Construido sobre la API TrueType de bajo nivel (text::truetype), no sobre
// html_ltr::FontProvider: ese proveedor esta acotado a los perfiles HTML
// (tamanos 8-48, pesos 400/700, Latin-1) y este no tiene esos limites.
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include "../text/truetype_cmap.h"
#include "../text/truetype_raster.h"
#include "../text/real_font_metrics.h"
#include "../text/font_tables.h"
#include "../text/font_kerning.h"
#include "../text/cmap_variations.h"
#include "../text/font_color.h"
#include "../text/shaped_run.h"
#include "pointer_set.h"
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aether::rendering::text::shaping { class LayoutTables; struct ShapePlan; }

namespace aether::rendering::general {
namespace tt = aether::rendering::text::truetype;

class TextHost final {
public:
 enum class AddStatus { ok, invalid, unsupported, limit };
 struct GlyphInfo { std::shared_ptr<const tt::Outline> outline; std::uint16_t advance{}; bool drawable{}; bool ok{}; };
 struct Face {
  std::string family; // en minusculas
  int weight{400};
  // Estilo CSS de la cara (T3.6): 0 normal, 1 italic, 2 oblique
  // (AETHER_FONT_FACE_STYLE_*). Una cara sintetica es la oblicua que se
  // fabrica al vuelo cuando la familia no trae cursiva ni oblicua: comparte
  // fuente, mapas y tablas con su cara base y solo cambia el rasterizado.
  int style{0};
  bool synthetic_oblique{};
  // Negrita sintetica (font-synthesis-weight: auto): la cara elegida pesa
  // menos de 600 y se pidio 600 o mas. Mismos avances; la mascara se engrosa.
  bool synthetic_bold{};
  // Gemelas sinteticas ya creadas de esta cara registrada: [0] oblicua,
  // [1] negrita, [2] negrita oblicua.
  Face* twins[3]{};
  std::shared_ptr<const text::FontSource> source;
  std::shared_ptr<const tt::ValidatedFace> face;
  std::shared_ptr<const tt::UnicodeMap> map;
  tt::FontVerticalMetrics vertical{};
  std::unordered_map<std::uint32_t,std::uint32_t> codepoints; // cp -> glifo+1; 0 = sin glifo
  std::unordered_map<std::uint16_t,GlyphInfo> glyphs;
  // Caches con el cuadro de su ultimo uso, para desalojar las menos usadas
  // recientemente en vez de vaciarlo todo (T1.6).
  struct CachedInstance { std::shared_ptr<const text::FontInstance> font; std::uint64_t used{}; };
  struct CachedMask { std::shared_ptr<const text::GlyphMaskA8> mask; std::uint64_t used{}; std::size_t bytes{}; };
  std::unordered_map<std::int32_t,CachedInstance> instances; // por size_26_6
  std::unordered_map<std::uint64_t,CachedMask> masks;
  double x_height_units{-1};
  // Tablas completas (head, hhea, OS/2, post) de T3.2. Si no se pueden leer,
  // la cara sigue valiendo con `vertical` y has_tables=false; las decoraciones
  // usan entonces la posicion y el grosor de reserva.
  tt::FontMetrics tables{};
  bool has_tables{};
  // Kerning de la cara (T3.4), leido la primera vez que hace falta.
  std::shared_ptr<const tt::Kerning> kerning;
  bool kerning_read{};
  // Secuencias de variacion (cmap formato 14, T3.7); nullptr si no trae.
  std::shared_ptr<const tt::VariationMap> variations;
  // Modelado OpenType (T7.1): tablas de disposicion de la cara, leidas la
  // primera vez que hacen falta, y planes por escritura, sentido y kerning.
  std::shared_ptr<const text::shaping::LayoutTables> layout;
  std::unordered_map<std::uint64_t,std::shared_ptr<const text::shaping::ShapePlan>> plans;
  // Glifos en color por capas (COLR version 0 y CPAL), leidos la primera vez
  // que hacen falta; nullptr si la cara no trae color.
  std::shared_ptr<const tt::ColorGlyphs> color;
  bool color_read{};
 };
 struct LineMetrics { double ascent{}, descent{}, gap{}; double natural()const noexcept{return ascent+descent+gap;} };
 // Donde cae una linea colocada, en pixeles de dispositivo: inicio de la pluma,
 // ancho pintado (con letter-spacing), linea base entera y las metricas de
 // decoracion de la cara primaria (T3.5).
 struct LineGeometry { double x{},width{},baseline{}; tt::DecorationMetrics decoration{}; };
 // Subrayado, tachado y linea superior de la cara a ese tamano: las tablas de
 // la fuente o, si no se pudieron leer, la reserva de tt::decoration_metrics.
 static tt::DecorationMetrics decoration_metrics(const Face&,double size_px) noexcept;
 // Radio de engrosado de la negrita sintetica, en pixeles, por lado.
 static double synthetic_bold_radius(double size_px) noexcept;
 // offset_x/offset_y: desplazamiento del glifo desde su pluma, en px (y hacia
 // arriba); solo los da el modelado OpenType (marcas colocadas por GPOS).
 struct ShapedGlyph { Face* face{}; std::uint16_t glyph{}; std::uint32_t cluster{}; double advance{}; bool drawable{}; double offset_x{},offset_y{}; };
 struct Line { std::vector<ShapedGlyph> glyphs; double width{}; std::uint32_t missing{}; };

 // `style` -1 = el que declara la propia fuente (OS/2 fsSelection y
 // head.macStyle); 0, 1 o 2 lo fija el anfitrion (descriptor de @font-face).
 AddStatus add_font(std::string_view family,int weight,std::vector<std::uint8_t> bytes,int style=-1);
 bool add_alias(std::string_view alias,std::string_view family);
 bool empty()const noexcept{return faces_.empty();}
 // Cambia (con un valor nunca usado por otro TextHost) cada vez que una cara
 // o un alias nuevo puede cambiar lo que resuelve el texto. Las caches de
 // glifos y lineas no lo cambian: devuelven los mismos bytes.
 std::uint64_t generation()const noexcept{return generation_;}
 // Primera familia registrada de la lista CSS (o alias); si ninguna, la familia
 // por defecto. Dentro de la familia, el algoritmo de CSS Fonts 4 (5.2): primero
 // el estilo (italic: italic, oblique, normal; oblique: oblique, italic, normal;
 // normal: normal, oblique, italic) y despues el peso. Si se pide italic u
 // oblique y la familia solo tiene caras normales, devuelve la oblicua
 // sintetica de la cara elegida (font-synthesis-style: auto).
 Face* select(std::string_view family_list,int weight,int style=0) noexcept;
 static LineMetrics line_metrics(const Face&,double size_px) noexcept;
 // Avances sin redondear, en px. `spacing` (letter-spacing) NO se incluye.
 // Con kerning activo, el ajuste de cada par va sumado al avance del primer
 // glifo (y al del segundo lo que GPOS le asigne), asi que medir y pintar con
 // la misma linea da el mismo ancho.
 //
 // Reserva (T3.7) de un caracter que la cara primaria no tiene, en este orden:
 // las demas familias de `family_list` (lista CSS, cada una con el peso mas
 // cercano al de la primaria), la cadena del anfitrion (set_fallback_families)
 // y, por ultimo, todas las caras en orden de registro. Si nadie lo tiene, el
 // glifo de caracter ausente de la primaria, contado en `missing`.
 // Un selector de variacion no se pinta: elige la forma del caracter anterior
 // (cmap formato 14) en su cara o, si su cara no tiene esa secuencia, en la
 // primera cara de la reserva que la tenga.
 // `style` es el estilo pedido: la reserva elige en cada familia con el.
 Line shape(std::string_view utf8,Face& primary,double size_px,std::string_view family_list={},int style=0);
 // Cadena de reserva configurable por el anfitrion (familias, en orden). Cambiarla
 // cambia la generacion y vacia las lineas colocadas.
 void set_fallback_families(std::vector<std::string> families);
 // Cobertura de una familia en la reserva: fuera de estos tramos (inclusivos)
 // la familia solo se usa si ninguna otra de la reserva tiene el caracter.
 // Vacio: toda su cmap. Segoe UI Emoji trae por defecto la de DirectWrite
 // (text/windows_fallback.h), para que el modulo de Windows elija como Direct2D.
 struct CodeRange { std::uint32_t first{},last{}; };
 void set_family_coverage(std::string_view family,std::vector<CodeRange> ranges);
 // true si la reserva puede sacar `cp` de la cara sin salirse de su cobertura.
 bool serves(const Face&,std::uint32_t cp)const noexcept;
 const std::vector<std::string>& fallback_families()const noexcept{return fallback_;}
 // Kerning entre pares (T3.4). Desactivado por defecto: el layout del motor
 // solo mide igual que se pinta cuando usa este host para medir (roadmap,
 // regla de la fase 3). Cambiarlo cambia la generacion y vacia las lineas.
 void set_kerning(bool on) noexcept;
 bool kerning()const noexcept{return kerning_;}
 // Modelado OpenType propio (T7.1): GSUB (ligaduras, formas contextuales,
 // composicion de marcas), GPOS (kerning por pares y por clases, marcas) o la
 // tabla kern, por tramos de una misma cara y escritura cortados en los
 // espacios, igual que el kerning de T3.4. El kerning sigue a set_kerning.
 // Desactivado por defecto por la misma regla de la fase 3. Cambiarlo cambia la
 // generacion y vacia las lineas.
 void set_shaping(bool on) noexcept;
 bool shaping()const noexcept{return shaping_;}
 // Direccion base del parrafo para la bidireccionalidad (T7.2): izquierda a
 // derecha (por defecto, la de CSS), derecha a izquierda, o la del primer
 // caracter fuerte de la linea (UAX #9, P2-P3; izquierda a derecha si no hay).
 // Solo cuenta con el modelado activo. Cambiarla cambia la generacion y vacia
 // las lineas.
 enum class BaseDirection : std::uint8_t { ltr, rtl, first_strong };
 void set_base_direction(BaseDirection d) noexcept;
 BaseDirection base_direction()const noexcept{return base_direction_;}
 // Cache de lineas modeladas: con el modelado activo, shape() guarda cada
 // resultado por texto, familias, cara, tamano y estilo, porque modelar cuesta
 // unas 25 veces mas que el camino sin modelado y el layout mide las mismas
 // palabras una y otra vez. Se vacia cuando cambia la generacion (fuentes,
 // alias, reserva, kerning, modelado o direccion) y entera al llegar al tope.
 // Capas de color de la cara (COLR version 0 y CPAL, leidas la primera vez);
 // nullptr si no tiene. Una cara con color es la que se prefiere para los
 // caracteres que se pintan como emoji (Emoji_Presentation o con U+FE0F).
 const tt::ColorGlyphs* color_of(Face&) noexcept;
 // true si la cara pinta `cp` (seguido de `next`, que puede ser un selector de
 // variacion) con capas de color: el glifo que le toca tiene capas COLR. Una
 // fuente de emoji puede tener la forma de texto en monocromo y la de emoji en
 // color tras U+FE0F (Segoe UI Emoji lo hace asi).
 bool color_glyph(Face&,std::uint32_t cp,std::uint32_t next);
 static constexpr std::size_t max_shaped_lines=16384;
 std::size_t shaped_lines()const noexcept{return shaped_.size();}
 std::uint64_t shaped_hits()const noexcept{return shaped_hits_;}
 std::uint64_t shaped_misses()const noexcept{return shaped_misses_;}
 std::shared_ptr<const text::FontInstance> instance(Face&,std::int32_t size_26_6);
 // Mascara A8 del glifo en la fase horizontal dada (0..63); nullptr si el
 // rasterizador la rechaza. phase_y es siempre 0 (linea base en pixel entero).
 std::shared_ptr<const text::GlyphMaskA8> mask(Face&,const std::shared_ptr<const text::FontInstance>&,std::uint16_t glyph,unsigned phase_x);
 // Glifo que `mask` rechaza por grande (mas de 128 px, o antes si tiene muchas
 // aristas): su mascara en baldosas de glyph_tile px alineadas a su caja, solo
 // las que tocan `visible` (pixeles respecto al origen del glifo, y hacia
 // abajo) y tienen tinta. Cada baldosa es una mascara de la misma fuente cuyo
 // glyph_id lleva su numero en los 16 bits altos, y se guarda como las demas.
 // false: tampoco se puede asi.
 static constexpr int glyph_tile=256;
 bool mask_tiles(Face&,const std::shared_ptr<const text::FontInstance>&,std::uint16_t glyph,unsigned phase_x,
                 tt::RasterWindow visible,std::vector<std::shared_ptr<const text::GlyphMaskA8>>& out);
 // Retira las lineas colocadas que no se usaron en el cuadro anterior y, si
 // las caches pasan de su limite, desaloja las mascaras e instancias usadas
 // hace mas tiempo hasta quedar en tres cuartos del limite (T1.6). Con cada
 // mascara o instancia desalojada se retiran las lineas que la usan, para que
 // un cuadro nunca mezcle dos objetos con la misma clave. Llamar solo entre
 // frames: dentro de un cuadro la cache puede pasar del limite.
 void trim_caches() noexcept;
 // Limites de las caches de mascaras (bytes) e instancias (numero).
 static constexpr std::size_t default_mask_byte_limit=48u*1024u*1024u;
 static constexpr std::size_t default_instance_limit=256;
 void set_cache_limits(std::size_t mask_bytes,std::size_t instances) noexcept {mask_limit_=mask_bytes;instance_limit_=instances;}
 std::size_t cached_mask_bytes()const noexcept{return mask_bytes_;}
 std::size_t cached_instances()const noexcept;
 std::uint64_t evictions()const noexcept{return evictions_;}
 // Lineas de texto ya colocadas, conservadas entre cuadros (T2.3). La clave
 // describe todas las entradas de la colocacion (texto, familia, peso,
 // alineacion, tamano, espaciado, rectangulo y desplazamientos), asi que la
 // misma clave da exactamente los mismos runs. Se vacian al anadir fuentes o
 // al vaciar las caches de mascaras, porque los runs las referencian.
 // Color propio de un run colocado: una capa de un glifo en color (COLR) con
 // el color de su paleta. Sin `set`, el run va con el color del texto.
 struct RunColor { bool set{}; float r{},g{},b{},a{}; };
 struct PlacedLine {
  std::vector<std::pair<std::shared_ptr<const text::ShapedRun>,float>> runs; // run y linea base
  std::vector<RunColor> colors; // vacio, o uno por run
  std::vector<std::shared_ptr<const text::GlyphMaskA8>> masks; // todas las que usa la linea
  std::int32_t size_26_6{};
  LineGeometry geometry{};
  std::uint32_t glyphs{},missing{};
  bool tiled{};             // lleva baldosas de letras grandes, las que se ven en `visible`
  tt::RasterWindow visible{};
  std::uint64_t used{};
 };
 static constexpr std::size_t max_placed_lines=16384;
 const PlacedLine* find_line(std::string_view key) noexcept;
 void keep_line(std::string_view key,PlacedLine line);
 std::size_t placed_lines()const noexcept{return lines_.size();}
 // Mascaras ya anadidas al cuadro en curso; se vacia en cada resolve_text.
 PointerSet& frame_masks() noexcept{return frame_masks_;}
 aether_text_metrics_t measure(const char* text,const aether_computed_style_t* style,float used_line_height,float max_width) noexcept;
 bool font_metrics(const aether_computed_style_t* style,aether_font_metrics_t* out) noexcept;
 // Paso y linea base de una linea de alto `pitch` (regla de Chrome); pitch<0 = normal.
 static double baseline_for(const LineMetrics&,double pitch) noexcept;
private:
 const GlyphInfo& glyph(Face&,std::uint16_t id);
 std::uint32_t lookup(Face&,std::uint32_t cp);
 std::vector<std::unique_ptr<Face>> faces_;
 std::vector<std::unique_ptr<Face>> synthetic_; // caras sinteticas, fuera del orden de registro
 std::vector<Face*> cached_; // todas las caras con caches: registradas y sinteticas
 std::unordered_map<std::string,std::string> aliases_;
 std::size_t mask_bytes_{};
 std::size_t mask_limit_{default_mask_byte_limit},instance_limit_{default_instance_limit};
 std::uint64_t evictions_{};
 std::uint64_t generation_{next_generation()};
 std::unordered_map<std::string,std::vector<CodeRange>> coverage_;
 bool kerning_{};
 bool shaping_{};
 BaseDirection base_direction_{BaseDirection::ltr};
 std::vector<std::string> fallback_; // en minusculas
 Face* best_face(std::string_view family,int weight,int style=0) noexcept;
 Face* synthetic_of(Face&,bool oblique,bool bold) noexcept;
 void fallback_order(std::vector<Face*>& out,const Face& primary,std::string_view family_list,int style);
 const tt::Kerning* kerning_of(Face&) noexcept;
 void apply_kerning(Line&,std::vector<std::uint32_t>& scripts,double size_px);
 Line shape_opentype(std::string_view utf8,Face& primary,double size_px,std::string_view family_list,int style);
 const text::shaping::ShapePlan& plan_of(Face&,std::uint32_t script,bool rtl);
 static std::uint64_t next_generation() noexcept;
 void evict() ;
 struct LineHash { using is_transparent=void; std::size_t operator()(std::string_view k)const noexcept{return std::hash<std::string_view>{}(k);} };
 std::unordered_map<std::string,PlacedLine,LineHash,std::equal_to<>> lines_;
 std::unordered_map<std::string,Line,LineHash,std::equal_to<>> shaped_;
 std::uint64_t shaped_generation_{};
 std::uint64_t shaped_hits_{},shaped_misses_{};
 std::string shaped_key_; // memoria de la clave, reutilizada entre llamadas
 std::uint64_t frame_{1};
 PointerSet frame_masks_;
};
// Decodificador UTF-8 tolerante: byte invalido -> U+FFFD y avanza un byte.
std::uint32_t decode_utf8(std::string_view s,std::size_t& i) noexcept;
}
