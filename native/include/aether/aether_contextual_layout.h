#ifndef AETHER_CONTEXTUAL_LAYOUT_H
#define AETHER_CONTEXTUAL_LAYOUT_H
#include <aether/aether.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Clones used geometry without sizing or invoking text measurement.
 * Source and clone are independently publishable, with bounded retained storage. */
AETHER_API aether_status_t aether_layout_clone_snapshot(aether_layout_result_t source, aether_layout_result_t* out);
/* Additive measurement contract. used_line_height is CSS px; flat style remains
 * the legacy projection and must not be used to infer line-height units. */
typedef aether_text_metrics_t (*aether_text_measurer_contextual_fn)(
    const char* text, const aether_computed_style_t* style,
    float used_line_height, float max_width, void* user_data);
AETHER_API void aether_layout_set_contextual_text_measurer(aether_layout_engine_t engine,
    aether_text_measurer_contextual_fn callback, void* user_data);
AETHER_API void aether_display_list_builder_set_contextual_text_measurer(aether_display_list_builder_t builder,
    aether_text_measurer_contextual_fn callback, void* user_data);
/* Text measurement options (ABI 0.41, AETHER_CAPABILITY_TEXT_MEASURE_OPTIONS).
 * AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE: the contextual text measurer receives
 * used_line_height == -1.0f when the computed line-height is `normal` (a real used value is never negative:
 * the parser rejects negative line-heights). The measurer must then return the font's natural line spacing as
 * height and its baseline; for text == "" it must return width 0 and the same height/baseline (the engine uses it
 * as the strut of an inline formatting context whose line-height is `normal`). Explicit values (number, length,
 * percentage) arrive as the used CSS px value, and a measurer may return height == used with a baseline outside
 * [0, height] (negative descent is honoured like CSS half-leading). Without the bit nothing changes: `normal`
 * arrives as 1.2 x font-size. Ignored while a layout is in progress; unknown bits are dropped.
 * The bit also selects the Chrome inline model (LH-02, engine only, no ABI change): the measurer's answer for ""
 * is the parent's strut as an (ascent = baseline, descent = height - baseline) pair for EVERY line-height (not
 * just `normal`), so its baseline must be A + floor((L - (A + D)) / 2) for integer A, D (CSS half-leading) and
 * its height the used line height L; atomic inline boxes (inline-block, <button>, ...) are then aligned on the
 * line baseline (baseline = last in-flow line box, first item of a block flex container, bottom margin edge for
 * empty/scroll-container/replaced boxes) and the line is max(ascent) + max(descent) of the strut and every box.
 * LH-02b: an inline element whose font-size, font-family or line-height differ from its parent's also asks "" for
 * ITS strut (same contract) and contributes it to every line it holds content on, also without text of its own.
 * INL-01a: the horizontal margin, border and padding of a non-atomic inline element take part in line layout
 * (start edge with the first content, end edge at the close tag; engine only, no ABI change).
 * V1a: `vertical-align` (baseline, sub, super, text-top, text-bottom, middle, <length>, <percentage>) moves inline boxes and atomic
 * inline boxes inside the line like Blink (inline_box_state.cc ApplyBaselineShift); `top` / `bottom` parse but behave as baseline
 * until V1b. Only the opted-in model runs it; hosts without the model keep baseline alignment.
 * <input> and the initial canvas stay top aligned (their vertical-align is ignored). The model is off
 * for hosts that did not opt in and while the html_ltr/native-text bridge is active (those keep the previous
 * top-aligned atomic geometry).
 * The display-list builder callback is never opted in (it only uses the width). */
#define AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE UINT32_C(1)
/* AETHER_TEXT_MEASURE_INLINE_FRAGMENTS (INL-01b, ABI 0.49): on top of the Chrome inline model above, the result keeps one rectangle per line for every
 * non-atomic inline element (aether_layout_result_get_inline_fragment*). It needs the rounded ascent / descent of every inline element's font, so the
 * font metrics callback (aether_layout_set_font_metrics, if registered) is asked once per distinct font and layout call EVEN WITHOUT `vertical-align`;
 * without the callback the strut pair of the measurer is used (ascent off by at most ceil(gap / 2)). Without this bit nothing is recorded and the font
 * metrics callback keeps being asked only for `vertical-align` values. Ignored without NORMAL_LINE_HEIGHT_NEGATIVE. */
#define AETHER_TEXT_MEASURE_INLINE_FRAGMENTS UINT32_C(2)
#define AETHER_TEXT_MEASURE_OPTIONS_KNOWN (AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE | AETHER_TEXT_MEASURE_INLINE_FRAGMENTS)
AETHER_API void aether_layout_set_text_measure_options(aether_layout_engine_t engine, uint32_t options);
/* Scrollbar model (ABI 0.47, AETHER_CAPABILITY_SCROLLBAR_MODEL). Default is overlay: bars take no layout space
 * (the historic engine behaviour, bit-identical for every existing document). A host that wants Chrome's classic
 * layout (scrollbars that take space from the scroll container, `::-webkit-scrollbar` thickness, `scrollbar-width`,
 * `scrollbar-gutter`) sets classic = 1. Rejected (AETHER_ERROR_INVALID_STATE) while a layout is in progress.
 * `size` must be sizeof(aether_scrollbar_model_t) (room to grow without a new ABI minor). auto_px is the native
 * ("auto") bar thickness in CSS px (Chrome headless / Fluent theme: 15; a Windows host may pass the OS metric);
 * `scrollbar-width:thin` is derived from it (2/3), never supplied. The engine multiplies by the document dpi_scale and
 * rounds to whole device pixels (Blink scrollbar_theme_fluent.cc:61-65: ClampRound); custom ::-webkit-scrollbar widths
 * are truncated (Blink layout_custom_scrollbar_part.cc: ToInt). auto_px must be finite in [0, 64]. */
typedef struct aether_scrollbar_model_s {
    uint32_t size;
    int32_t classic;
    float auto_px;
    uint32_t reserved;
} aether_scrollbar_model_t;
AETHER_API aether_status_t aether_layout_set_scrollbar_model(aether_layout_engine_t engine, const aether_scrollbar_model_t* model);
/* Font metrics callback (ABI 0.48, AETHER_CAPABILITY_FONT_METRICS). `vertical-align: middle` needs the PARENT font's x-height and
 * `text-top` / `text-bottom` its ascent / descent without leading (Blink FontMetrics::XHeight / FixedAscent / FixedDescent, which a text
 * measurer cannot express: the strut pair only carries ascent + half-leading). The callback receives the same style copy as the contextual
 * text measurer (font family, used family, size, weight; it is invoked under the same epoch guard, so a DOM mutation inside it fails the
 * layout) and fills `out`: `out->size` is set by the engine to sizeof(aether_font_metrics_t) (room to grow without a new minor);
 *   ascent, descent: CSS px, rounded to whole px like Blink (SimpleFontData, ascent/descent are rounded), positive; 0 = unknown;
 *   x_height: CSS px at style->font_size, NOT rounded (SkFontMetrics::fXHeight, the OS/2 sxHeight); 0 = unknown.
 * A non-OK status, a non-finite or non-positive value is "unknown": the engine then derives ascent / descent from the `normal` strut of the
 * same style (exact unless the face has an odd line gap; documented error <= ceil(gap/2) px on text-top/text-bottom) and uses
 * 0.56 x ascent for the x-height (Blink simple_font_data.cc:165). The engine asks once per distinct font and layout call and only when a
 * `middle` / `text-top` / `text-bottom` value is resolved; it is never called without the text-measure opt-in (the baseline model).
 * NULL fn clears. Rejected with AETHER_ERROR_INVALID_STATE while a layout is in progress. */
typedef struct aether_font_metrics_s {
    uint32_t size;
    float ascent;
    float descent;
    float x_height;
} aether_font_metrics_t;
typedef aether_status_t (*aether_font_metrics_fn)(const aether_computed_style_t* style, aether_font_metrics_t* out, void* user_data);
AETHER_API aether_status_t aether_layout_set_font_metrics(aether_layout_engine_t engine, aether_font_metrics_fn fn, void* user_data);
#ifdef __cplusplus
}
#endif
#endif
