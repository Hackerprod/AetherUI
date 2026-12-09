#ifndef AETHER_TEXT_EDIT_H
#define AETHER_TEXT_EDIT_H

#include "aether.h"
#include "aether_contextual_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Single-line text editing (TEXT-EDIT P1), ABI 0.50, AETHER_CAPABILITY_TEXT_EDIT (bit 14). Additive only: nothing in aether.h changes meaning.
 *
 * Model: the HOST keeps owning the control value (UTF-16, the unit of the DOM `value` / `selectionStart`) and the selection. The engine is a
 * state transformer plus a geometry service; it holds no document, no node and no per-control state, so it survives a host that rebuilds
 * its DOM on every update (the .NET host does).
 *
 *   aether_text_edit_apply        pure: {value, selection, command} -> the splice Blink's editing code would perform + the new selection.
 *                                 The host fires `beforeinput`, then adopts the splice (or drops it to veto), then fires `input`.
 *   aether_display_list_builder_* paint + geometry of the focused control: caret, horizontal scroll, click -> offset.
 *
 * All offsets are UTF-16 code units. The value is NOT NUL terminated. Lone surrogates are edited like Blink edits them; they are painted as
 * U+FFFD (the engine's text is UTF-8). `size` fields are sizeof() of the struct the caller compiled against and every `reserved` member must be 0.
 *
 * Blink behaviour ported by this API (third_party/blink/renderer): see native/src/editing/text_edit.h and text_edit_geometry.h for the
 * per-rule file:line references (editing_behavior.cc:94-181, selection_modifier.cc:774-831, typing_command.cc:937-1259 and :419-466,
 * editing_utilities.cc:722-873, state_machines/*.cc, text_field_input_type.cc:649-738, caret_rect.cc, scroll_into_view_util.cc:818-925).
 * Not part of 0.50 (later additive minors): selection extension (Shift+arrows), clipboard, word movement, IME composition, undo, pointer drag.
 */

#define AETHER_TEXT_EDIT_MOD_SHIFT 1u
#define AETHER_TEXT_EDIT_MOD_CTRL  2u
#define AETHER_TEXT_EDIT_MOD_ALT   4u
#define AETHER_TEXT_EDIT_MOD_META  8u

typedef uint32_t aether_text_edit_key_t;
#define AETHER_TEXT_EDIT_KEY_NONE      0u
#define AETHER_TEXT_EDIT_KEY_LEFT      1u
#define AETHER_TEXT_EDIT_KEY_RIGHT     2u
#define AETHER_TEXT_EDIT_KEY_HOME      3u
#define AETHER_TEXT_EDIT_KEY_END       4u
#define AETHER_TEXT_EDIT_KEY_BACKSPACE 5u
#define AETHER_TEXT_EDIT_KEY_DELETE    6u

typedef uint32_t aether_text_edit_command_kind_t;
#define AETHER_TEXT_EDIT_COMMAND_KEY_DOWN      1u  /* `key` + `modifiers`; the keydown default action (WM_KEYDOWN) */
#define AETHER_TEXT_EDIT_COMMAND_INSERT_TEXT   2u  /* `text`: committed characters (WM_CHAR, a whole surrogate pair at once) */
#define AETHER_TEXT_EDIT_COMMAND_SET_SELECTION 3u  /* `anchor` / `focus`: click-to-place, setSelectionRange */

typedef struct aether_text_edit_command_s {
    uint32_t size;                    /* sizeof(aether_text_edit_command_t) */
    aether_text_edit_command_kind_t kind;
    aether_text_edit_key_t key;       /* KEY_DOWN */
    uint32_t modifiers;               /* AETHER_TEXT_EDIT_MOD_* of the key event; KEY_DOWN only */
    const uint16_t* text;             /* INSERT_TEXT: UTF-16, may be NULL when text_length is 0 */
    size_t text_length;
    int32_t anchor;                   /* SET_SELECTION */
    int32_t focus;
    uint32_t reserved[4];             /* must be 0 */
} aether_text_edit_command_t;

typedef struct aether_text_edit_options_s {
    uint32_t size;                    /* sizeof(aether_text_edit_options_t) */
    int32_t max_length;               /* the maxlength attribute in UTF-16 units; < 0 = unlimited (text_field_input_type.cc:649-656) */
    uint32_t reserved[4];             /* must be 0 */
} aether_text_edit_options_t;

/* Blink InputEvent::InputType (core/events/input_event.cc) of the edit, 0 when the value does not change. Appended over time. */
typedef uint32_t aether_text_edit_input_type_t;
#define AETHER_TEXT_EDIT_INPUT_NONE                     0u
#define AETHER_TEXT_EDIT_INPUT_INSERT_TEXT              1u  /* "insertText" */
#define AETHER_TEXT_EDIT_INPUT_DELETE_CONTENT_BACKWARD  2u  /* "deleteContentBackward" */
#define AETHER_TEXT_EDIT_INPUT_DELETE_CONTENT_FORWARD   3u  /* "deleteContentForward" */

#define AETHER_TEXT_EDIT_RESULT_CONSUMED          1u  /* the default action was taken (also when it changed nothing): do not handle the key again */
#define AETHER_TEXT_EDIT_RESULT_VALUE_CHANGED     2u
#define AETHER_TEXT_EDIT_RESULT_SELECTION_CHANGED 4u

typedef struct aether_text_edit_result_s {
    uint32_t size;                    /* in: sizeof(aether_text_edit_result_t); the engine never writes past it */
    uint32_t flags;                   /* AETHER_TEXT_EDIT_RESULT_* */
    aether_text_edit_input_type_t input_type;
    int32_t replace_start;            /* the splice: new = old[0, replace_start) + replacement + old[replace_end, ) */
    int32_t replace_end;
    uint32_t replacement_length;      /* UTF-16 units written to `replacement` (or needed, with BUFFER_TOO_SMALL) */
    int32_t anchor;                   /* the selection after the command (always set) */
    int32_t focus;
    uint32_t reserved[4];
} aether_text_edit_result_t;

/* Pure: reads `value` and the selection, writes nothing but `replacement` and `result`. `replacement` needs at most command->text_length units
 * (a deletion needs none); with a smaller capacity the call returns AETHER_ERROR_BUFFER_TOO_SMALL with replacement_length set. Offsets are
 * clamped to value_length; a negative offset is AETHER_ERROR_INVALID_ARGUMENT. An unhandled key (unknown key, modifier combination of another
 * editing command) returns AETHER_OK with flags == 0. `options` may be NULL. */
AETHER_API aether_status_t aether_text_edit_apply(
    const aether_text_edit_command_t* command, const aether_text_edit_options_t* options,
    const uint16_t* value, size_t value_length, int32_t anchor, int32_t focus,
    uint16_t* replacement, size_t replacement_capacity, aether_text_edit_result_t* result);

/* ---- paint + geometry of one control ------------------------------------------------------------------------------------------------ */

#define AETHER_TEXT_EDIT_VIEW_CARET_VISIBLE 1u  /* the blink phase: the host toggles it every GetCaretBlinkTime() (Blink frame_caret.cc:169-194, 353-357) */

/* A snapshot the host passes with every build / query. The engine copies `value`. The control's text is read from here, never from the DOM, so
 * the geometry always matches the value the host edited (frozen/contextual documents included). */
typedef struct aether_text_edit_view_s {
    uint32_t size;                    /* sizeof(aether_text_edit_view_t) */
    uint32_t flags;                   /* AETHER_TEXT_EDIT_VIEW_* */
    const uint16_t* value;            /* UTF-16 value of the control (the real value, not the password bullets) */
    size_t value_length;
    int32_t anchor;                   /* selection, UTF-16 units; a range paints no caret */
    int32_t focus;
    float scroll_x;                   /* horizontal scroll of the inner editor, CSS px >= 0 (aether_..._text_edit_reveal produces it) */
    aether_font_metrics_fn font_metrics;   /* optional: the caret is as tall as ascent + descent; without it the strut of the measurer is used */
    void* font_metrics_user_data;
    uint32_t reserved[4];             /* must be 0 */
} aether_text_edit_view_t;

/* Paints the caret (and scrolls the text by view->scroll_x inside the content box) of `element` while it is the focused element of the build call.
 * NULL element or NULL view clears. Without a view the focused control keeps the historic caret fixed at the end of the text (every existing
 * display list is bit-identical). The view is borrowed per builder and copied. */
AETHER_API aether_status_t aether_display_list_builder_set_text_edit_view(
    aether_display_list_builder_t builder, aether_node_t element, const aether_text_edit_view_t* view);

/* Geometry queries; the layout / style map are the ones of the build. All lengths are CSS px in LAYOUT space (the space of the layout box rects,
 * before any ancestor scroll offset; subtract the scroll offsets of the ancestors from a window point first, exactly like the hit test).
 *
 * offset_at_point: the caret offset for a click at layout-space x (Blink ShapeResult::CaretOffsetForHitTest: nearer side of the cluster, the
 *   exact middle goes left). The text origin is the content box left, view->scroll_x applies.
 * caret_rect: the caret rectangle of UTF-16 offset `offset` as painted (device-pixel snapped, BarCaretWidth wide, ascent + descent tall).
 * reveal: the minimal scroll_x that keeps the caret of `offset` visible when starting from view->scroll_x (ScrollAlignment::ToEdgeIfNeeded, clamped
 *   to the scrollable width). Call it after every edit / selection change and store the result in the host's view state.
 * Prefix text is measured with an unbounded width (a value wider than the box is not wrapped). */
AETHER_API aether_status_t aether_display_list_builder_text_edit_offset_at_point(
    aether_display_list_builder_t builder, aether_layout_result_t layout, aether_style_map_t styles, aether_node_t element,
    const aether_text_edit_view_t* view, float x, int32_t* out_offset);
AETHER_API aether_status_t aether_display_list_builder_text_edit_caret_rect(
    aether_display_list_builder_t builder, aether_layout_result_t layout, aether_style_map_t styles, aether_node_t element,
    const aether_text_edit_view_t* view, int32_t offset, aether_rectf* out_rect);
AETHER_API aether_status_t aether_display_list_builder_text_edit_reveal(
    aether_display_list_builder_t builder, aether_layout_result_t layout, aether_style_map_t styles, aether_node_t element,
    const aether_text_edit_view_t* view, int32_t offset, float* out_scroll_x);

#ifdef __cplusplus
}
#endif

#endif
