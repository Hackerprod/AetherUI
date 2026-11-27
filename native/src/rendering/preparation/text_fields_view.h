#pragma once
#include <aether/rendering/preparation/paint_snapshot.hpp>
#include <string_view>
namespace aether::rendering::preparation {
// Internal nonowning text fields; callers retain backing strings/resources.
struct TextFieldsView {
 std::string_view text;Rect rect;std::string_view font_family;float font_size;
 std::int32_t font_weight,text_align;Color color;aether_bool_t wrap;
};
using NativeTextCheck=std::optional<ErrorCode>(*)(const void*) noexcept;
std::optional<ErrorCode> validate_text_fields(TextFieldsView,std::size_t&,NativeTextCheck,const void*) noexcept;
template<class TextType> TextFieldsView text_fields(const TextType& t) noexcept {
 return {{t.text.data(),t.text.size()},t.rect,{t.font_family.data(),t.font_family.size()},t.font_size,t.font_weight,t.text_align,t.color,t.wrap};
}
// Ciclo 13 (Cambio 8): TextShadow no tiene campo `color` propio (el color
// vive en shadow.color); la plantilla no compilaria para ella. Sobrecarga
// no-plantilla con coincidencia exacta: el color es el de la sombra.
inline TextFieldsView text_fields(const TextShadow& t) noexcept {
 return {{t.text.data(),t.text.size()},t.rect,{t.font_family.data(),t.font_family.size()},t.font_size,t.font_weight,t.text_align,t.shadow.color,t.wrap};
}
}
