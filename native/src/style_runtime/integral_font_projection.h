#pragma once
#include <aether/aether_contextual_style.h>
// DPI-01 (font rounding): the flat projection of font-size / line-height is NOT rounded to whole device pixels (Chrome keeps
// fractional computed sizes). The restricted B0 / html_ltr profile (integer-size inventory, "floor(size) == size" gates) opts in to
// the legacy half-up rounding at fractional dpi right after creating its runtime. Internal, not part of the C ABI.
void aether_style_runtime_set_integral_font_projection(aether_style_runtime_t runtime, bool enabled) noexcept;
