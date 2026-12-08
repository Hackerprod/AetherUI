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
 * <input> and the initial canvas stay top aligned; vertical-align is not parsed (baseline only). The model is off
 * for hosts that did not opt in and while the html_ltr/native-text bridge is active (those keep the previous
 * top-aligned atomic geometry).
 * The display-list builder callback is never opted in (it only uses the width). */
#define AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE UINT32_C(1)
#define AETHER_TEXT_MEASURE_OPTIONS_KNOWN AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE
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
#ifdef __cplusplus
}
#endif
#endif
