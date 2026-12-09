#pragma once
// TEXT-EDIT P1: the document-independent editing state transformer.
//
// The host keeps owning the value (UTF-16, like Blink's inner-editor Text node and the .NET/JS strings) and the selection; this module
// maps {value, selection, command} to the edit Blink would perform: a splice of the old value plus the new selection. No DOM, no state.
// Offsets are UTF-16 code units (the DOM selectionStart / selectionEnd unit), exactly the unit the Blink state machines work in.
//
// Blink references (third_party/blink/renderer, checkout D:\AetherUI\work\chromium-src):
//   core/editing/editing_behavior.cc:94-181          key table (the P1 rows: Left, Right, Home, End, Ctrl+Home/End, Backspace, Shift+Backspace, Delete)
//   core/editing/selection_modifier.cc:774-831       ModifyMovingLeft/Right: a caret moves one grapheme, a range collapses to its start / end (LTR)
//   core/editing/commands/typing_command.cc:937-960  AdjustSelectionForBackwardDelete (NarrowSelectionToBackwardDeletionUnit only for a caret
//                                                    extended by plain Backspace, :957-958), :968-1100 DeleteKeyPressed (a range is deleted as is,
//                                                    :976-980; kCharacter granularity only), :1161-1259 ForwardDeleteKeyPressed (no narrowing)
//   core/editing/editing_utilities.cc:753-873        PreviousGraphemeBoundaryOf / PreviousBackwardDeletionOffsetOf / NextGraphemeBoundaryOf /
//                                                    NarrowSelectionToBackwardDeletionUnit
//   core/editing/commands/typing_command.cc:419-466,464-465  InsertText: FilterBeforeTextInserted, "Do nothing if no need to delete and insert"
//   core/html/forms/text_field_input_type.cc:649-656,676-738 LimitLength / FilterBeforeTextInserted
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace aether::editing {

constexpr std::uint32_t kModShift = 1, kModCtrl = 2, kModAlt = 4, kModMeta = 8;   // == Blink WebInputEvent modifiers collapsed to the 4 used here

enum class edit_key : std::uint32_t { none = 0, left = 1, right = 2, home = 3, end = 4, backspace = 5, delete_forward = 6 };
enum class edit_command_kind : std::uint32_t { key_down = 1, insert_text = 2, set_selection = 3 };
// Blink InputEvent::InputType names (core/events/input_event.cc table), the subset P1 produces.
enum class input_type : std::uint32_t { none = 0, insert_text = 1, delete_content_backward = 2, delete_content_forward = 3 };

struct selection_range {
    std::size_t anchor = 0;
    std::size_t focus = 0;
    std::size_t start() const { return anchor < focus ? anchor : focus; }
    std::size_t end() const { return anchor < focus ? focus : anchor; }
    bool collapsed() const { return anchor == focus; }
};

struct edit_command {
    edit_command_kind kind = edit_command_kind::key_down;
    edit_key key = edit_key::none;
    std::uint32_t modifiers = 0;
    std::u16string_view text;       // insert_text payload
    std::size_t anchor = 0;         // set_selection
    std::size_t focus = 0;
};

struct edit_options {
    std::int64_t max_length = -1;   // HTMLInputElement maxlength in UTF-16 units; < 0 = none
};

struct edit_result {
    bool consumed = false;          // the default action of the key / text event was taken (also when it changed nothing, like Blink's handled key)
    bool value_changed = false;
    bool selection_changed = false;
    input_type type = input_type::none;
    std::size_t replace_start = 0;  // the splice: value' = value[0, replace_start) + replacement + value[replace_end, )
    std::size_t replace_end = 0;
    std::u16string replacement;
    selection_range selection;      // the selection after the command (always set)
};

// text_field_input_type.cc:649-656.
std::u16string_view limit_length(std::u16string_view text, std::size_t max_length);
// text_field_input_type.cc:676-738 FilterBeforeTextInserted (`old_length` / `selection_length` of the control; max_length < 0 = none).
std::u16string filter_before_text_inserted(std::u16string_view text, std::size_t old_length, std::size_t selection_length, std::int64_t max_length);

edit_result apply_edit(const edit_command& command, std::u16string_view value, selection_range selection, const edit_options& options);

// UTF-16 <-> UTF-8 (surrogate-safe: a lone surrogate becomes U+FFFD, malformed UTF-8 bytes become U+FFFD one per byte).
std::string utf16_to_utf8(std::u16string_view text);
std::u16string utf8_to_utf16(std::string_view text);
// The UTF-8 byte offset of UTF-16 offset `offset16` of `value` (the offset inside a surrogate pair rounds down to the pair start).
std::size_t utf8_offset_of_utf16(std::u16string_view value, std::size_t offset16);

} // namespace aether::editing
