#pragma once
// T1.2, paso 4: lo que un backend sabe pintar, separado de la planificación.
//
// El planificador (`plan_events` en software/render_kernel.h) consulta estas
// capacidades en lugar de tener los límites escritos en cada rama. Un cuadro
// que pide algo fuera de ellas se rechaza entero, antes de tocar la
// superficie, y el resultado dice qué capacidad faltó (`Refusal`). Nada se
// pinta aproximado: una capacidad que falta es un rechazo, nunca un dibujo
// distinto.
//
// Este archivo no depende de ningún backend. La CPU publica sus valores en
// `software::render_kernel::cpu_capabilities`. Quien llama puede pasar unas
// capacidades más estrictas (por ejemplo, las comunes a dos backends para
// elegir entre ellos), pero nunca más amplias: el núcleo de la CPU usa la
// intersección con las suyas (`narrow`).
//
// Lo que no está aquí no es una capacidad sino validez o seguridad: el rango
// de coordenadas que protege las conversiones a entero, la rejilla de 1/64 del
// texto, los recursos que faltan y los presupuestos de trabajo y memoria
// (T1.3) siguen en el núcleo.
#include <algorithm>
#include <cstdint>

namespace aether::rendering::resolved {

// Por qué se rechazó un cuadro sin pintarlo (Status::unsupported).
enum class Refusal : std::uint8_t {
 none,
 dpi,                  // densidad de píxeles fuera de las admitidas
 transform,            // transformación que no es una traslación
 coordinates,          // geometría fuera del rango de coordenadas
 radii,                // radios no uniformes, o mayores que media caja
 nested_rounded_clip,  // recorte redondeado dentro de otro, o figura que no lo admite dentro de uno
 degenerate_stroke,    // trazo con grosor sobre una línea central sin área
 border_style,         // estilo de borde no admitido
 border_radii,         // grupo de bordes con esquinas redondeadas
 dashed_border,        // borde discontinuo fuera de los límites de grosor o de trazos
 shadow_shape,         // sombra interior o con esquinas redondeadas
 shadow_extent,        // caja, desplazamiento o expansión de la sombra demasiado grandes
 shadow_blur,          // desenfoque de sombra fuera de rango
 text_shadow,          // sombra de texto con desenfoque, expansión o desplazamiento no admitidos
 text_position,        // texto fuera de la rejilla de 1/64 o del rango
 text_clip,            // texto bajo un recorte que este rasterizador no aplica a glifos
 resource,             // falta el recurso (máscaras, corrida de glifos, imagen)
 backdrop,             // filtro de fondo que el backend no pinta (T4.9)
 command,              // comando que el backend no conoce
 count
};

inline constexpr const char* refusal_name(Refusal r) noexcept {
 switch(r) {
  case Refusal::none:return "none";
  case Refusal::dpi:return "dpi";
  case Refusal::transform:return "transform";
  case Refusal::coordinates:return "coordinates";
  case Refusal::radii:return "radii";
  case Refusal::nested_rounded_clip:return "nested_rounded_clip";
  case Refusal::degenerate_stroke:return "degenerate_stroke";
  case Refusal::border_style:return "border_style";
  case Refusal::border_radii:return "border_radii";
  case Refusal::dashed_border:return "dashed_border";
  case Refusal::shadow_shape:return "shadow_shape";
  case Refusal::shadow_extent:return "shadow_extent";
  case Refusal::shadow_blur:return "shadow_blur";
  case Refusal::text_shadow:return "text_shadow";
  case Refusal::text_position:return "text_position";
  case Refusal::text_clip:return "text_clip";
  case Refusal::resource:return "resource";
  case Refusal::backdrop:return "backdrop";
  case Refusal::command:return "command";
  case Refusal::count:break;
 }
 return "?";
}

struct BackendCapabilities {
 // Densidades de píxeles admitidas, una por bit: 1, 1.25, 1.5 y 2.
 std::uint8_t dpi_mask{};
 bool affine_transforms{};          // false: solo traslaciones
 bool rounded_shapes{};             // rellenos, trazos y degradados con radio
 bool rounded_clips{};              // recortes con radio
 bool non_uniform_radii{};          // false: un solo radio circular por figura
 bool non_uniform_fills{};          // rellenos de color con radios por esquina o elipticos (T4.2)
 bool non_uniform_clips{};          // recortes con radios por esquina o elipticos (T4.2)
 bool non_uniform_gradients{};      // degradados con radios por esquina o elipticos (T4.2)
 bool non_uniform_strokes{};        // trazos con radios por esquina o elipticos (T4.2)
 bool nested_rounded_clips{};       // false: un recorte redondeado activo como mucho
 bool rounded_borders{};            // grupos de bordes con esquinas redondeadas
 bool rounded_dashed_borders{};     // lados discontinuos en grupos con esquinas redondeadas (T4.2)
 bool rounded_layered_borders{};    // doble, groove, ridge, inset y outset con esquinas redondeadas (T4.4)
 bool rounded_dotted_borders{};     // punteado con esquinas redondeadas (T4.4, cuarto paso)
 bool borders_in_rounded_clip{};
 std::uint32_t border_styles{};     // un bit por AETHER_BORDER_STYLE_*
 double dashed_min_thickness{};     // grosor de un lado discontinuo
 double dashed_max_thickness{};
 double dashed_max_segments{};      // longitud / (6 * grosor) por lado
 bool inset_shadows{};
 bool rounded_shadows{};
 bool shadows_in_rounded_clip{};
 double shadow_max_extent{};        // ancho, alto, desplazamiento y expansión
 double shadow_max_blur{};
 double shadow_min_blur{};          // desenfoque mínimo distinto de cero
 bool blurred_text_shadows{};
 bool spread_text_shadows{};
 double text_shadow_max_offset{};
 bool backdrop_filters{};           // filtro de lo ya pintado, con radios como un relleno (T4.9)

 static constexpr std::uint8_t dpi_bit(double dpi) noexcept {
  return dpi==1?1:dpi==1.25?2:dpi==1.5?4:dpi==2?8:0;
 }
 constexpr bool admits_dpi(double dpi) const noexcept {const auto b=dpi_bit(dpi);return b!=0 && (dpi_mask&b)!=0;}
 constexpr bool admits_border_style(std::uint32_t style) const noexcept {return style<32 && (border_styles>>style&1u)!=0;}
};

// Lo que pueden pintar dos backends a la vez: cada capacidad booleana tiene que
// estar en los dos y cada límite es el más estricto.
inline constexpr BackendCapabilities narrow(const BackendCapabilities& a,const BackendCapabilities& b) noexcept {
 BackendCapabilities r{};
 r.dpi_mask=std::uint8_t(a.dpi_mask&b.dpi_mask);
 r.affine_transforms=a.affine_transforms&&b.affine_transforms;
 r.rounded_shapes=a.rounded_shapes&&b.rounded_shapes;
 r.rounded_clips=a.rounded_clips&&b.rounded_clips;
 r.non_uniform_radii=a.non_uniform_radii&&b.non_uniform_radii;
 r.non_uniform_fills=a.non_uniform_fills&&b.non_uniform_fills;
 r.non_uniform_clips=a.non_uniform_clips&&b.non_uniform_clips;
 r.non_uniform_gradients=a.non_uniform_gradients&&b.non_uniform_gradients;
 r.non_uniform_strokes=a.non_uniform_strokes&&b.non_uniform_strokes;
 r.nested_rounded_clips=a.nested_rounded_clips&&b.nested_rounded_clips;
 r.rounded_borders=a.rounded_borders&&b.rounded_borders;
 r.rounded_dashed_borders=a.rounded_dashed_borders&&b.rounded_dashed_borders;
 r.rounded_layered_borders=a.rounded_layered_borders&&b.rounded_layered_borders;
 r.rounded_dotted_borders=a.rounded_dotted_borders&&b.rounded_dotted_borders;
 r.borders_in_rounded_clip=a.borders_in_rounded_clip&&b.borders_in_rounded_clip;
 r.border_styles=a.border_styles&b.border_styles;
 r.dashed_min_thickness=std::max(a.dashed_min_thickness,b.dashed_min_thickness);
 r.dashed_max_thickness=std::min(a.dashed_max_thickness,b.dashed_max_thickness);
 r.dashed_max_segments=std::min(a.dashed_max_segments,b.dashed_max_segments);
 r.inset_shadows=a.inset_shadows&&b.inset_shadows;
 r.rounded_shadows=a.rounded_shadows&&b.rounded_shadows;
 r.shadows_in_rounded_clip=a.shadows_in_rounded_clip&&b.shadows_in_rounded_clip;
 r.shadow_max_extent=std::min(a.shadow_max_extent,b.shadow_max_extent);
 r.shadow_max_blur=std::min(a.shadow_max_blur,b.shadow_max_blur);
 r.shadow_min_blur=std::max(a.shadow_min_blur,b.shadow_min_blur);
 r.blurred_text_shadows=a.blurred_text_shadows&&b.blurred_text_shadows;
 r.spread_text_shadows=a.spread_text_shadows&&b.spread_text_shadows;
 r.text_shadow_max_offset=std::min(a.text_shadow_max_offset,b.text_shadow_max_offset);
 r.backdrop_filters=a.backdrop_filters&&b.backdrop_filters;
 return r;
}

inline constexpr bool operator==(const BackendCapabilities& a,const BackendCapabilities& b) noexcept {
 return a.dpi_mask==b.dpi_mask && a.affine_transforms==b.affine_transforms && a.non_uniform_radii==b.non_uniform_radii && a.non_uniform_fills==b.non_uniform_fills && a.non_uniform_clips==b.non_uniform_clips && a.non_uniform_gradients==b.non_uniform_gradients && a.non_uniform_strokes==b.non_uniform_strokes &&
  a.rounded_shapes==b.rounded_shapes && a.rounded_clips==b.rounded_clips &&
  a.nested_rounded_clips==b.nested_rounded_clips && a.rounded_borders==b.rounded_borders && a.rounded_dashed_borders==b.rounded_dashed_borders && a.rounded_layered_borders==b.rounded_layered_borders && a.rounded_dotted_borders==b.rounded_dotted_borders &&
  a.borders_in_rounded_clip==b.borders_in_rounded_clip && a.border_styles==b.border_styles &&
  a.dashed_min_thickness==b.dashed_min_thickness && a.dashed_max_thickness==b.dashed_max_thickness &&
  a.dashed_max_segments==b.dashed_max_segments && a.inset_shadows==b.inset_shadows && a.rounded_shadows==b.rounded_shadows &&
  a.shadows_in_rounded_clip==b.shadows_in_rounded_clip && a.shadow_max_extent==b.shadow_max_extent &&
  a.shadow_max_blur==b.shadow_max_blur && a.shadow_min_blur==b.shadow_min_blur &&
  a.blurred_text_shadows==b.blurred_text_shadows && a.spread_text_shadows==b.spread_text_shadows &&
  a.text_shadow_max_offset==b.text_shadow_max_offset && a.backdrop_filters==b.backdrop_filters;
}

} // namespace aether::rendering::resolved
