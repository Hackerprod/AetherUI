#pragma once

#include <aether/aether.h>
#include <string>

#include "../primitives/presentation_text.h"

/* Canonical text-transform representation used by intrinsic measurement, layout,
   controls, and display-list emission. */
std::string aether_apply_text_transform(const std::string& value, int32_t text_transform);

// Seed only the existing whitespace-delimited capitalization algorithm.
std::string aether_apply_text_transform(const std::string& value, int32_t text_transform, bool starts_word);

// Ciclo 25 (Cambio 7 / D-CAP-THREAD): primitiva compartida de hilado de
// capitalize. El transform preserva "es espacio" (solo cambian a-z/A-Z),
// asi que actualizar desde el byte fuente o desde el transformado es
// equivalente; se actualiza desde el transformado, espejo de
// collect_text_items (layout_engine.cpp:1861).
inline void cap_note_byte(bool& starts_word, unsigned char byte) {
    starts_word = aether::presentation_space_byte(byte) != 0;
}
