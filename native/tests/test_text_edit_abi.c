/* TEXT-EDIT P1 (ABI 0.50): the C surface of aether_text_edit.h compiles as C11, the capability bit and version are advertised, and
 * aether_text_edit_apply validates its arguments, reports the Blink splice and never writes outside the caller's buffers. */
#include <aether/aether_text_edit.h>
#include <stdio.h>
#include <string.h>

_Static_assert(AETHER_ABI_VERSION_MINOR >= 50u, "text edit lives in ABI 0.50");
_Static_assert(AETHER_CAPABILITY_TEXT_EDIT == (UINT64_C(1) << 14), "capability bit 14");
/* The managed mirrors (NativeTextEdit*) pin these sizes on 64-bit hosts. */
_Static_assert(sizeof(void*) != 8 || sizeof(aether_text_edit_command_t) == 56, "command size");
_Static_assert(sizeof(void*) != 8 || sizeof(aether_text_edit_result_t) == 48, "result size");
_Static_assert(sizeof(void*) != 8 || sizeof(aether_text_edit_options_t) == 24, "options size");
_Static_assert(sizeof(void*) != 8 || sizeof(aether_text_edit_view_t) == 72, "view size");

static int failures = 0;
#define EXPECT(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL %s (line %d)\n", msg, __LINE__); ++failures; } } while (0)

static aether_text_edit_command_t command(uint32_t kind) {
    aether_text_edit_command_t c;
    memset(&c, 0, sizeof c);
    c.size = (uint32_t)sizeof c;
    c.kind = kind;
    return c;
}
static aether_text_edit_result_t result_struct(void) {
    aether_text_edit_result_t r;
    memset(&r, 0, sizeof r);
    r.size = (uint32_t)sizeof r;
    return r;
}

int main(void) {
    EXPECT(AETHER_ABI_VERSION_GET_MINOR(aether_abi_version()) >= 50u, "runtime minor >= 50");
    EXPECT((aether_abi_capabilities() & AETHER_CAPABILITY_TEXT_EDIT) != 0, "capability advertised");

    /* "abcd", caret 2, type U+0058 'X' -> splice [2,2) + "X", caret 3. */
    const uint16_t value[4] = {'a', 'b', 'c', 'd'};
    const uint16_t x[1] = {'X'};
    uint16_t out[8] = {0};
    aether_text_edit_command_t c = command(AETHER_TEXT_EDIT_COMMAND_INSERT_TEXT);
    c.text = x; c.text_length = 1;
    aether_text_edit_result_t r = result_struct();
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 2, 2, out, 8, &r) == AETHER_OK, "insert ok");
    EXPECT((r.flags & AETHER_TEXT_EDIT_RESULT_CONSUMED) && (r.flags & AETHER_TEXT_EDIT_RESULT_VALUE_CHANGED), "insert flags");
    EXPECT(r.input_type == AETHER_TEXT_EDIT_INPUT_INSERT_TEXT && r.replace_start == 2 && r.replace_end == 2 && r.replacement_length == 1 && out[0] == 'X', "insert splice");
    EXPECT(r.anchor == 3 && r.focus == 3, "caret after the inserted text");

    /* Backspace at 3 -> removes [2,3), no replacement text, a zero-capacity buffer is fine. */
    c = command(AETHER_TEXT_EDIT_COMMAND_KEY_DOWN);
    c.key = AETHER_TEXT_EDIT_KEY_BACKSPACE;
    r = result_struct();
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 3, 3, NULL, 0, &r) == AETHER_OK, "backspace ok");
    EXPECT(r.input_type == AETHER_TEXT_EDIT_INPUT_DELETE_CONTENT_BACKWARD && r.replace_start == 2 && r.replace_end == 3 && r.replacement_length == 0, "backspace splice");

    /* maxlength through the options struct. */
    aether_text_edit_options_t o;
    memset(&o, 0, sizeof o);
    o.size = (uint32_t)sizeof o;
    o.max_length = 4;
    c = command(AETHER_TEXT_EDIT_COMMAND_INSERT_TEXT);
    c.text = x; c.text_length = 1;
    r = result_struct();
    EXPECT(aether_text_edit_apply(&c, &o, value, 4, 4, 4, out, 8, &r) == AETHER_OK && !(r.flags & AETHER_TEXT_EDIT_RESULT_VALUE_CHANGED), "maxlength refuses");

    /* BUFFER_TOO_SMALL reports the needed length. */
    const uint16_t abc[3] = {'a', 'b', 'c'};
    c.text = abc; c.text_length = 3;
    r = result_struct();
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 0, 0, out, 1, &r) == AETHER_ERROR_BUFFER_TOO_SMALL && r.replacement_length == 3, "buffer too small");

    /* Validation: NULLs, struct sizes, reserved fields, unknown kinds / keys, negative offsets. */
    r = result_struct();
    c = command(AETHER_TEXT_EDIT_COMMAND_KEY_DOWN);
    EXPECT(aether_text_edit_apply(NULL, NULL, value, 4, 0, 0, out, 8, &r) == AETHER_ERROR_NULL_ARG, "null command");
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 0, 0, out, 8, NULL) == AETHER_ERROR_NULL_ARG, "null result");
    EXPECT(aether_text_edit_apply(&c, NULL, NULL, 4, 0, 0, out, 8, &r) == AETHER_ERROR_NULL_ARG, "null value with length");
    c.size = 4;
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 0, 0, out, 8, &r) == AETHER_ERROR_INVALID_ARGUMENT, "short command struct");
    c = command(AETHER_TEXT_EDIT_COMMAND_KEY_DOWN);
    c.reserved[2] = 1;
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 0, 0, out, 8, &r) == AETHER_ERROR_INVALID_ARGUMENT, "reserved must be zero");
    c = command(99u);
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 0, 0, out, 8, &r) == AETHER_ERROR_INVALID_ARGUMENT, "unknown kind");
    c = command(AETHER_TEXT_EDIT_COMMAND_KEY_DOWN);
    c.key = 99u;
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 0, 0, out, 8, &r) == AETHER_ERROR_INVALID_ARGUMENT, "unknown key");
    c.key = AETHER_TEXT_EDIT_KEY_LEFT;
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, -1, 0, out, 8, &r) == AETHER_ERROR_INVALID_ARGUMENT, "negative offset");
    r.size = 8;
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 0, 0, out, 8, &r) == AETHER_ERROR_INVALID_ARGUMENT, "short result struct");

    /* An unhandled modifier row returns OK with no flags (Shift+Left is P2a). */
    r = result_struct();
    c = command(AETHER_TEXT_EDIT_COMMAND_KEY_DOWN);
    c.key = AETHER_TEXT_EDIT_KEY_LEFT;
    c.modifiers = AETHER_TEXT_EDIT_MOD_SHIFT;
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 2, 2, out, 8, &r) == AETHER_OK && r.flags == 0 && r.anchor == 2 && r.focus == 2, "unhandled modifier row");

    /* Click-to-place and Home / End. */
    c = command(AETHER_TEXT_EDIT_COMMAND_SET_SELECTION);
    c.anchor = 1; c.focus = 9;   /* clamped to the value length */
    r = result_struct();
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 0, 0, out, 8, &r) == AETHER_OK && r.anchor == 1 && r.focus == 4 && (r.flags & AETHER_TEXT_EDIT_RESULT_SELECTION_CHANGED), "set selection clamps");
    c = command(AETHER_TEXT_EDIT_COMMAND_KEY_DOWN);
    c.key = AETHER_TEXT_EDIT_KEY_HOME;
    r = result_struct();
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 3, 3, out, 8, &r) == AETHER_OK && r.focus == 0, "Home");
    c.key = AETHER_TEXT_EDIT_KEY_END;
    EXPECT(aether_text_edit_apply(&c, NULL, value, 4, 1, 1, out, 8, &r) == AETHER_OK && r.focus == 4, "End");

    /* The builder side validates its view too. */
    aether_display_list_builder_t builder = NULL;
    EXPECT(aether_display_list_builder_create(NULL, NULL, &builder) == AETHER_OK && builder, "builder");
    aether_text_edit_view_t view;
    memset(&view, 0, sizeof view);
    view.size = (uint32_t)sizeof view;
    view.value = value; view.value_length = 4;
    EXPECT(aether_display_list_builder_set_text_edit_view(builder, (aether_node_t)builder, &view) == AETHER_OK, "view accepted");
    view.reserved[0] = 1;
    EXPECT(aether_display_list_builder_set_text_edit_view(builder, (aether_node_t)builder, &view) == AETHER_ERROR_INVALID_ARGUMENT, "view reserved");
    view.reserved[0] = 0; view.flags = 8u;
    EXPECT(aether_display_list_builder_set_text_edit_view(builder, (aether_node_t)builder, &view) == AETHER_ERROR_INVALID_ARGUMENT, "unknown view flag");
    view.flags = 0; view.scroll_x = -1.f;
    EXPECT(aether_display_list_builder_set_text_edit_view(builder, (aether_node_t)builder, &view) == AETHER_ERROR_INVALID_ARGUMENT, "negative scroll");
    EXPECT(aether_display_list_builder_set_text_edit_view(builder, NULL, NULL) == AETHER_OK, "clear");
    aether_display_list_builder_destroy(builder);

    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("text_edit_abi OK");
    return 0;
}
