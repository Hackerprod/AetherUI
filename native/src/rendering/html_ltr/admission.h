#pragma once
#include <aether/aether.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aether::rendering::html_ltr {
// Ciclo 26 (Cambios 1 y 2): colapso de junta — una racha de espacios
// que cruza una frontera de segmento colapsa a un solo espacio. Misma
// regla en la admision (Recognizer::element) y en verify_dom: el DOM
// conserva el texto en crudo (el layout lo coloca verbatim) y el
// inventario guarda el directo colapsado; la comparacion aplica la
// misma regla a ambos lados. No toca el interior de un segmento ni
// los espacios inicial/final (text() los sigue rechazando).
inline void append_collapsed(std::string& direct, std::string_view segment) {
    std::size_t i = 0; while (i < segment.size() && segment[i] == ' ') ++i;
    if (!direct.empty() && direct.back() == ' ') direct.append(segment.substr(i));
    else if (i > 0) { direct.push_back(' '); direct.append(segment.substr(i)); }
    else direct.append(segment);
}
// Private typed failure. The C entry point maps this and catches allocation errors.
// Contains no authored strings or dynamic diagnostic payload.
struct Error { aether_status_t status; };
struct InheritedStyle {
    unsigned font_size = 16, font_weight = 400, line_height = 24;
    aether_font_style_t font_style = AETHER_FONT_STYLE_NORMAL; /* Ciclo 23 (Cambio 4(a)). */
    aether_text_transform_t text_transform = AETHER_TEXT_TRANSFORM_NONE; /* Ciclo 24 (Cambio 2(a)). */
    std::uint32_t color_rgb = 0x202020;
};
struct Trivia { std::size_t before_child; std::string text; };
struct Node {
    static constexpr std::size_t no_parent = static_cast<std::size_t>(-1);
    std::string tag;
    std::size_t parent = no_parent;
    std::string text;
    std::string type, value, placeholder, src; // Ciclo 12: src del <img>.
    std::vector<std::pair<std::string,std::string>> declarations;
    // Ciclo 21 (Cambio 1(c)): propiedades cuyo valor declarado se
    // resolvio desde rem/em y se reescribio a px. Es lo que permite a
    // length() exigir el entero fisico solo para lo resuelto desde
    // rem/em (session_validation.h, Cambio 2(b)); los px autorados no
    // se marcan.
    // P0-01a (Cambio 3(e), D-MARKER): renombrado a contextual_resolved:
    // el vector marca tambien lo resuelto desde unidades de viewport
    // (vh/vw/dvh/svh/lvh) y desde calc() (admission.cpp, Cambio 3(b)/3(c)).
    std::vector<std::string> contextual_resolved;
    std::vector<std::size_t> children;
    std::vector<Trivia> trivia;
    InheritedStyle inherited;
    bool input() const noexcept { return tag == "input"; }
    bool control() const noexcept { return input() || tag == "button"; }
    bool leaf() const noexcept { return tag == "h1" || tag == "p" || tag == "button"; }
};
struct Inventory { std::vector<Node> nodes; std::size_t scalar_count = 0, leaf_count = 0, control_count = 0; };
// Shared UTF-8 decoder and scalar repertoire. Authored grammar may impose
// additional syntax restrictions; runtime text must not reuse those restrictions.
// Decoder rejects NUL and malformed UTF-8 with INVALID_ARGUMENT.
std::uint32_t decode_scalar_utf8(std::string_view, std::size_t& offset);
constexpr bool repertoire_scalar(std::uint32_t cp) noexcept {
    return (cp >= 32 && cp <= 126) || (cp >= 160 && cp <= 255 && cp != 173);
}
// Recognizes only the authored grammar; it never invokes the tolerant DOM parser.
// Every string in the inventory is owned. All structural/text limits precede DOM.
Inventory admit(std::string_view html, std::uint32_t profile = 1, float viewport_width = 0, float viewport_height = 0);
}
