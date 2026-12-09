// TEXT-EDIT P1 (ABI 0.50): aether_text_edit_apply, the document-independent editing state transformer. See aether_text_edit.h and
// src/editing/text_edit.h for the Blink rules it ports.
#include <aether/aether_text_edit.h>

#include "../editing/text_edit.h"

#include <algorithm>
#include <new>

extern "C" {

AETHER_API aether_status_t aether_text_edit_apply(
    const aether_text_edit_command_t* command, const aether_text_edit_options_t* options,
    const uint16_t* value, size_t value_length, int32_t anchor, int32_t focus,
    uint16_t* replacement, size_t replacement_capacity, aether_text_edit_result_t* result)
{
    using namespace aether::editing;
    if (!command || !result) return AETHER_ERROR_NULL_ARG;
    if (command->size < sizeof(aether_text_edit_command_t) || result->size < sizeof(aether_text_edit_result_t)) return AETHER_ERROR_INVALID_ARGUMENT;
    if (options && options->size < sizeof(aether_text_edit_options_t)) return AETHER_ERROR_INVALID_ARGUMENT;
    for (const auto r : command->reserved) if (r != 0) return AETHER_ERROR_INVALID_ARGUMENT;
    if (options) for (const auto r : options->reserved) if (r != 0) return AETHER_ERROR_INVALID_ARGUMENT;
    if (!value && value_length != 0) return AETHER_ERROR_NULL_ARG;
    if (anchor < 0 || focus < 0) return AETHER_ERROR_INVALID_ARGUMENT;

    edit_command native;
    switch (command->kind) {
    case AETHER_TEXT_EDIT_COMMAND_KEY_DOWN:
        native.kind = edit_command_kind::key_down;
        if (command->key > AETHER_TEXT_EDIT_KEY_DELETE) return AETHER_ERROR_INVALID_ARGUMENT;
        native.key = static_cast<edit_key>(command->key);
        native.modifiers = command->modifiers;
        break;
    case AETHER_TEXT_EDIT_COMMAND_INSERT_TEXT:
        native.kind = edit_command_kind::insert_text;
        if (!command->text && command->text_length != 0) return AETHER_ERROR_NULL_ARG;
        native.text = std::u16string_view(reinterpret_cast<const char16_t*>(command->text), command->text_length);
        break;
    case AETHER_TEXT_EDIT_COMMAND_SET_SELECTION:
        native.kind = edit_command_kind::set_selection;
        if (command->anchor < 0 || command->focus < 0) return AETHER_ERROR_INVALID_ARGUMENT;
        native.anchor = static_cast<std::size_t>(command->anchor);
        native.focus = static_cast<std::size_t>(command->focus);
        break;
    default:
        return AETHER_ERROR_INVALID_ARGUMENT;   // unknown kinds are rejected, never guessed
    }

    edit_options native_options;
    if (options) native_options.max_length = options->max_length;
    try {
        const std::u16string_view text(reinterpret_cast<const char16_t*>(value), value_length);
        const auto edit = apply_edit(native, text, {static_cast<std::size_t>(anchor), static_cast<std::size_t>(focus)}, native_options);
        result->flags = (edit.consumed ? AETHER_TEXT_EDIT_RESULT_CONSUMED : 0u) | (edit.value_changed ? AETHER_TEXT_EDIT_RESULT_VALUE_CHANGED : 0u) |
                        (edit.selection_changed ? AETHER_TEXT_EDIT_RESULT_SELECTION_CHANGED : 0u);
        result->input_type = static_cast<aether_text_edit_input_type_t>(edit.type);
        result->replace_start = static_cast<int32_t>(edit.replace_start);
        result->replace_end = static_cast<int32_t>(edit.replace_end);
        result->replacement_length = static_cast<uint32_t>(edit.replacement.size());
        result->anchor = static_cast<int32_t>(edit.selection.anchor);
        result->focus = static_cast<int32_t>(edit.selection.focus);
        if (edit.replacement.size() > replacement_capacity) return AETHER_ERROR_BUFFER_TOO_SMALL;
        if (!edit.replacement.empty()) {
            if (!replacement) return AETHER_ERROR_NULL_ARG;
            std::copy(edit.replacement.begin(), edit.replacement.end(), reinterpret_cast<char16_t*>(replacement));
        }
        return AETHER_OK;
    } catch (const std::bad_alloc&) {
        return AETHER_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return AETHER_ERROR_INTERNAL;
    }
}

} // extern "C"
