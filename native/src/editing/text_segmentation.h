#pragma once
// TEXT-EDIT P1: literal port of Blink's editing text-segmentation state machines over UTF-16 code units.
//
// Blink sources (third_party/blink/renderer/core/editing, checkout D:\AetherUI\work\chromium-src):
//   state_machines/state_machine_util.cc:19-24,36-110      IsGraphemeBreak (NOT UAX #29: virama + Lo rule, Tamil excluded, GB11 without ExtPict Extend*)
//   state_machines/forward_grapheme_boundary_state_machine.cc, backward_grapheme_boundary_state_machine.cc
//   state_machines/backspace_state_machine.cc
//   editing_utilities.cc:722-743 FindNextBoundaryOffset, :753-765 PreviousGraphemeBoundaryOf, :767-778 PreviousBackwardDeletionOffsetOf,
//                        :780-791 NextGraphemeBoundaryOf
// The machines are fed UTF-16 code units exactly like Blink (lone surrogates behave as in Blink); the engine's other text is UTF-8, so the
// hosts' UTF-16 strings are edited as UTF-16 and only converted to UTF-8 for painting (text_edit.h conversions).
#include <cstddef>
#include <string_view>

namespace aether::editing {

enum class machine_state { invalid, need_more_code_unit, need_following_code_unit, finished };

// state_machine_util.cc:36-110. Both arguments are scalar values; never both regional indicators (Blink NOTREACHED).
bool is_grapheme_break(char32_t prev_code_point, char32_t next_code_point);

class backward_grapheme_boundary_machine {
public:
    machine_state feed_preceding_code_unit(char16_t code_unit);
    machine_state tell_end_of_preceding_text();
    int finalize_and_get_boundary_offset();
private:
    enum class state { start, start_wait_lead_surrogate, search, search_wait_lead_surrogate, count_ris, count_ris_wait_lead_surrogate, finished };
    machine_state move_to(state next);
    machine_state stay();
    machine_state finish();
    char16_t trail_surrogate_ = 0;
    char32_t next_code_point_ = 0x110000;
    int boundary_offset_ = 0;
    int preceding_ris_count_ = 0;
    state state_ = state::start;
};

class forward_grapheme_boundary_machine {
public:
    machine_state feed_preceding_code_unit(char16_t code_unit);
    machine_state feed_following_code_unit(char16_t code_unit);
    machine_state tell_end_of_preceding_text();
    int finalize_and_get_boundary_offset();
private:
    enum class state { count_ris, count_ris_wait_lead_surrogate, start_forward, start_forward_wait_trail_surrogate, search, search_wait_trail_surrogate, finished };
    machine_state move_to(state next);
    machine_state stay();
    machine_state finish();
    void finish_with_end_of_text();
    char16_t pending_code_unit_ = 0;
    int boundary_offset_ = 0;
    int preceding_ris_count_ = 0;
    char32_t prev_code_point_ = 0x110000;
    state state_ = state::count_ris;
};

class backspace_machine {
public:
    machine_state feed_preceding_code_unit(char16_t code_unit);
    machine_state tell_end_of_preceding_text();
    int finalize_and_get_boundary_offset();
private:
    enum class state {
        start, before_line_feed, before_keycap, before_vs_and_keycap, before_emoji_modifier, before_vs_and_emoji_modifier, before_vs,
        before_zwj_emoji, before_zwj, before_vs_and_zwj, odd_numbered_ris, even_numbered_ris, before_tag_term, in_tag_sequence, finished
    };
    machine_state move_to(state next);
    machine_state stay();
    machine_state finish();
    int code_units_to_be_deleted_ = 0;
    char16_t trail_surrogate_ = 0;
    state state_ = state::start;
    int last_seen_vs_code_units_ = 0;
    bool processing_tag_sequence_base_ = false;
};

// editing_utilities.cc:753-765: offset of the grapheme boundary before `current` (`current <= 1` or beyond the end: current - 1).
std::size_t previous_grapheme_boundary_of(std::u16string_view text, std::size_t current);
// editing_utilities.cc:767-778: where Backspace's BackspaceStateMachine would start deleting (`current <= 1`: 0).
std::size_t previous_backward_deletion_offset_of(std::u16string_view text, std::size_t current);
// editing_utilities.cc:780-791: offset of the grapheme boundary after `current` (`current >= length - 1`: current + 1).
std::size_t next_grapheme_boundary_of(std::u16string_view text, std::size_t current);

} // namespace aether::editing
