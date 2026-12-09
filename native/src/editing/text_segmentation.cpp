#include "text_segmentation.h"

#include "text_properties.h"

namespace aether::editing {
namespace {

constexpr char32_t kMaxCodePoint = 0x10FFFF;
constexpr char32_t kZeroWidthJoiner = 0x200D;
constexpr char32_t kCombiningEnclosingKeycap = 0x20E3;
constexpr char32_t kCancelTag = 0xE007F;

bool is_lead(char32_t u) { return (u & 0xFFFFFC00u) == 0xD800u; }
bool is_trail(char32_t u) { return (u & 0xFFFFFC00u) == 0xDC00u; }
char32_t get_supplementary(char32_t lead, char32_t trail) { return (lead << 10) + trail - ((0xD800u << 10) + 0xDC00u - 0x10000u); }
int length_of(char32_t cp) { return cp <= 0xFFFF ? 1 : 2; }

} // namespace

// state_machine_util.cc:36-110.
bool is_grapheme_break(char32_t prev_code_point, char32_t next_code_point) {
    using gb = grapheme_break;
    const gb prev_prop = grapheme_cluster_break(prev_code_point);
    const gb next_prop = grapheme_cluster_break(next_code_point);

    // GB3
    if (prev_prop == gb::cr && next_prop == gb::lf) return false;
    // GB4
    if (prev_prop == gb::control || prev_prop == gb::cr || prev_prop == gb::lf) return true;
    // GB5
    if (next_prop == gb::control || next_prop == gb::cr || next_prop == gb::lf) return true;
    // GB6
    if (prev_prop == gb::l && (next_prop == gb::l || next_prop == gb::v || next_prop == gb::lv || next_prop == gb::lvt)) return false;
    // GB7
    if ((prev_prop == gb::lv || prev_prop == gb::v) && (next_prop == gb::v || next_prop == gb::t)) return false;
    // GB8
    if ((prev_prop == gb::lvt || prev_prop == gb::t) && next_prop == gb::t) return false;
    // GB8a: Blink NOTREACHED for two regional indicators (the machines count them); report a break.
    if (is_regional_indicator(prev_code_point) && is_regional_indicator(next_code_point)) return true;
    // GB9 / GB9a
    if (next_prop == gb::extend || next_code_point == kZeroWidthJoiner || next_prop == gb::spacing_mark) return false;
    // GB9b
    if (prev_prop == gb::prepend) return false;
    // Cluster Indic syllables together (state_machine_util.cc:97-101).
    if (is_indic_syllabic_category_virama(prev_code_point) && is_other_letter(next_code_point)) return false;
    // GB11, ZWJ x Extended_Pictographic (without the ExtPict Extend* prefix)
    if (prev_code_point == kZeroWidthJoiner && is_extended_pictographic_gb11(next_code_point)) return false;
    // GB999
    return true;
}

// ------------------------------------------------------------------------------ backward grapheme boundary
machine_state backward_grapheme_boundary_machine::move_to(state next) {
    state_ = next;
    return machine_state::need_more_code_unit;
}
machine_state backward_grapheme_boundary_machine::stay() { return machine_state::need_more_code_unit; }
machine_state backward_grapheme_boundary_machine::finish() {
    state_ = state::finished;
    return machine_state::finished;
}

machine_state backward_grapheme_boundary_machine::feed_preceding_code_unit(char16_t code_unit) {
    switch (state_) {
    case state::start:
        if (is_trail(code_unit)) {
            trail_surrogate_ = code_unit;
            return move_to(state::start_wait_lead_surrogate);
        }
        if (is_lead(code_unit)) {
            boundary_offset_ = -1;   // Lonely lead surrogate. Move to previous offset.
            return finish();
        }
        next_code_point_ = code_unit;
        boundary_offset_ -= 1;
        return move_to(state::search);
    case state::start_wait_lead_surrogate:
        if (!is_lead(code_unit)) {
            boundary_offset_ = -1;   // Lonely trail surrogate. Move to previous offset.
            return finish();
        }
        next_code_point_ = get_supplementary(code_unit, trail_surrogate_);
        boundary_offset_ = -2;
        trail_surrogate_ = 0;
        return move_to(state::search);
    case state::search:
        if (is_trail(code_unit)) {
            trail_surrogate_ = code_unit;
            return move_to(state::search_wait_lead_surrogate);
        }
        if (is_lead(code_unit)) return finish();   // Lonely lead surrogate.
        if (is_grapheme_break(code_unit, next_code_point_)) return finish();
        next_code_point_ = code_unit;
        boundary_offset_ -= 1;
        return stay();
    case state::search_wait_lead_surrogate: {
        if (!is_lead(code_unit)) return finish();   // Lonely trail surrogate.
        const char32_t code_point = get_supplementary(code_unit, trail_surrogate_);
        trail_surrogate_ = 0;
        if (is_regional_indicator(next_code_point_) && is_regional_indicator(code_point)) {
            preceding_ris_count_ = 1;
            return move_to(state::count_ris);
        }
        if (is_grapheme_break(code_point, next_code_point_)) return finish();
        next_code_point_ = code_point;
        boundary_offset_ -= 2;
        return move_to(state::search);
    }
    case state::count_ris:
        if (is_trail(code_unit)) {
            trail_surrogate_ = code_unit;
            return move_to(state::count_ris_wait_lead_surrogate);
        }
        if (preceding_ris_count_ % 2 != 0) boundary_offset_ -= 2;
        return finish();
    case state::count_ris_wait_lead_surrogate:
        if (is_lead(code_unit)) {
            const char32_t code_point = get_supplementary(code_unit, trail_surrogate_);
            trail_surrogate_ = 0;
            if (is_regional_indicator(code_point)) {
                ++preceding_ris_count_;
                return move_to(state::count_ris);
            }
        }
        if (preceding_ris_count_ % 2 != 0) boundary_offset_ -= 2;
        return finish();
    case state::finished:
        break;
    }
    return machine_state::invalid;
}

machine_state backward_grapheme_boundary_machine::tell_end_of_preceding_text() {
    switch (state_) {
    case state::start:
        return finish();   // Did nothing.
    case state::start_wait_lead_surrogate:
        boundary_offset_ = -1;   // Lonely trail surrogate. Move to before of it.
        return finish();
    case state::search:
    case state::search_wait_lead_surrogate:
        return finish();
    case state::count_ris:
    case state::count_ris_wait_lead_surrogate:
        if (preceding_ris_count_ % 2 != 0) boundary_offset_ -= 2;
        return finish();
    case state::finished:
        break;
    }
    return machine_state::invalid;
}

int backward_grapheme_boundary_machine::finalize_and_get_boundary_offset() {
    if (state_ != state::finished) tell_end_of_preceding_text();
    return boundary_offset_;
}

// ------------------------------------------------------------------------------ forward grapheme boundary
machine_state forward_grapheme_boundary_machine::move_to(state next) {
    state_ = next;
    if (next == state::start_forward) return machine_state::need_following_code_unit;
    return machine_state::need_more_code_unit;
}
machine_state forward_grapheme_boundary_machine::stay() { return machine_state::need_more_code_unit; }
machine_state forward_grapheme_boundary_machine::finish() {
    state_ = state::finished;
    return machine_state::finished;
}

machine_state forward_grapheme_boundary_machine::feed_preceding_code_unit(char16_t code_unit) {
    switch (state_) {
    case state::count_ris:
        if (is_trail(code_unit)) {
            pending_code_unit_ = code_unit;
            return move_to(state::count_ris_wait_lead_surrogate);
        }
        return move_to(state::start_forward);
    case state::count_ris_wait_lead_surrogate:
        if (is_lead(code_unit)) {
            const char32_t code_point = get_supplementary(code_unit, pending_code_unit_);
            pending_code_unit_ = 0;
            if (is_regional_indicator(code_point)) {
                ++preceding_ris_count_;
                return move_to(state::count_ris);
            }
        }
        pending_code_unit_ = 0;
        return move_to(state::start_forward);
    default:
        break;
    }
    return machine_state::invalid;
}

machine_state forward_grapheme_boundary_machine::feed_following_code_unit(char16_t code_unit) {
    switch (state_) {
    case state::start_forward:
        if (is_trail(code_unit)) {   // Lonely trail surrogate.
            boundary_offset_ = 1;
            return finish();
        }
        if (is_lead(code_unit)) {
            pending_code_unit_ = code_unit;
            return move_to(state::start_forward_wait_trail_surrogate);
        }
        prev_code_point_ = code_unit;
        boundary_offset_ = 1;
        return move_to(state::search);
    case state::start_forward_wait_trail_surrogate:
        if (is_trail(code_unit)) {
            prev_code_point_ = get_supplementary(pending_code_unit_, code_unit);
            boundary_offset_ = 2;
            pending_code_unit_ = 0;
            return move_to(state::search);
        }
        boundary_offset_ = 1;   // Lonely lead surrogate.
        return finish();
    case state::search:
        if (is_lead(code_unit)) {
            pending_code_unit_ = code_unit;
            return move_to(state::search_wait_trail_surrogate);
        }
        if (is_trail(code_unit)) return finish();   // Lonely trail surrogate.
        if (is_grapheme_break(prev_code_point_, code_unit)) return finish();
        prev_code_point_ = code_unit;
        boundary_offset_ += 1;
        return stay();
    case state::search_wait_trail_surrogate: {
        if (!is_trail(code_unit)) return finish();   // Lonely lead surrogate.
        const char32_t code_point = get_supplementary(pending_code_unit_, code_unit);
        pending_code_unit_ = 0;
        if (is_regional_indicator(prev_code_point_) && is_regional_indicator(code_point)) {
            if (preceding_ris_count_ % 2 == 0) boundary_offset_ += 2;   // Odd numbered RI case, prev_code_point_ is also RI.
            return finish();
        }
        if (is_grapheme_break(prev_code_point_, code_point)) return finish();
        prev_code_point_ = code_point;
        boundary_offset_ += 2;
        return move_to(state::search);
    }
    default:
        break;
    }
    return machine_state::invalid;
}

machine_state forward_grapheme_boundary_machine::tell_end_of_preceding_text() {
    pending_code_unit_ = 0;   // The preceding buffer may end with a lonely trail surrogate; it is only used to count RIs.
    return move_to(state::start_forward);
}

int forward_grapheme_boundary_machine::finalize_and_get_boundary_offset() {
    if (state_ != state::finished) finish_with_end_of_text();
    return boundary_offset_;
}

void forward_grapheme_boundary_machine::finish_with_end_of_text() {
    switch (state_) {
    case state::start_forward_wait_trail_surrogate:
        boundary_offset_ = 1;   // Lonely lead surrogate.
        return;
    default:
        return;
    }
}

// ------------------------------------------------------------------------------ backspace
machine_state backspace_machine::move_to(state next) {
    state_ = next;
    return machine_state::need_more_code_unit;
}
machine_state backspace_machine::stay() { return machine_state::need_more_code_unit; }
machine_state backspace_machine::finish() {
    state_ = state::finished;
    return machine_state::finished;
}

machine_state backspace_machine::feed_preceding_code_unit(char16_t code_unit) {
    char32_t code_point = code_unit;
    if (is_lead(code_unit)) {
        if (trail_surrogate_ == 0) {
            ++code_units_to_be_deleted_;   // Unpaired lead surrogate. Aborting with deleting broken surrogate.
            return machine_state::finished;
        }
        code_point = get_supplementary(code_unit, trail_surrogate_);
        trail_surrogate_ = 0;
    } else if (is_trail(code_unit)) {
        if (trail_surrogate_ != 0) return machine_state::finished;   // Unpaired trail surrogate.
        trail_surrogate_ = code_unit;
        return machine_state::need_more_code_unit;
    } else if (trail_surrogate_ != 0) {
        return machine_state::finished;   // Unpaired trail surrogate.
    }

    switch (state_) {
    case state::start:
        code_units_to_be_deleted_ = length_of(code_point);
        if (code_point == 0x000A) return move_to(state::before_line_feed);
        if (is_variation_selector(code_point)) return move_to(state::before_vs);
        if (is_regional_indicator(code_point)) return move_to(state::odd_numbered_ris);
        if (is_modifier(code_point)) return move_to(state::before_emoji_modifier);
        if (is_extended_pictographic_gb11(code_point)) return move_to(state::before_zwj_emoji);
        if (code_point == kCombiningEnclosingKeycap) return move_to(state::before_keycap);
        if (code_point == kCancelTag) return move_to(state::before_tag_term);   // Emoji tag sequences end with CANCEL TAG.
        return finish();
    case state::before_line_feed:
        if (code_point == 0x000D) ++code_units_to_be_deleted_;
        return finish();
    case state::before_keycap:
        if (is_variation_selector(code_point)) {
            last_seen_vs_code_units_ = length_of(code_point);
            return move_to(state::before_vs_and_keycap);
        }
        if (is_emoji_keycap_base(code_point)) code_units_to_be_deleted_ += length_of(code_point);
        return finish();
    case state::before_vs_and_keycap:
        if (is_emoji_keycap_base(code_point)) code_units_to_be_deleted_ += last_seen_vs_code_units_ + length_of(code_point);
        return finish();
    case state::before_emoji_modifier:
        if (is_variation_selector(code_point)) {
            last_seen_vs_code_units_ = length_of(code_point);
            return move_to(state::before_vs_and_emoji_modifier);
        }
        if (is_emoji_modifier_base(code_point)) {
            code_units_to_be_deleted_ += length_of(code_point);
            // If processing tag sequence base, finish here instead of looking for ZWJ sequences.
            if (processing_tag_sequence_base_) {
                processing_tag_sequence_base_ = false;
                return finish();
            }
            return move_to(state::before_zwj_emoji);
        }
        return finish();
    case state::before_vs_and_emoji_modifier:
        if (is_emoji_modifier_base(code_point)) code_units_to_be_deleted_ += last_seen_vs_code_units_ + length_of(code_point);
        return finish();
    case state::before_vs:
        if (is_extended_pictographic_gb11(code_point)) {
            code_units_to_be_deleted_ += length_of(code_point);
            if (processing_tag_sequence_base_) {
                processing_tag_sequence_base_ = false;
                return finish();
            }
            return move_to(state::before_zwj_emoji);
        }
        if (!is_variation_selector(code_point) && !has_combining_class(code_point)) code_units_to_be_deleted_ += length_of(code_point);
        return finish();
    case state::before_zwj_emoji:
        return code_point == kZeroWidthJoiner ? move_to(state::before_zwj) : finish();
    case state::before_zwj:
        if (is_extended_pictographic_gb11(code_point)) {
            code_units_to_be_deleted_ += length_of(code_point) + 1;   // +1 for ZWJ
            return is_modifier(code_point) ? move_to(state::before_emoji_modifier) : move_to(state::before_zwj_emoji);
        }
        if (is_variation_selector(code_point)) {
            last_seen_vs_code_units_ = length_of(code_point);
            return move_to(state::before_vs_and_zwj);
        }
        return finish();
    case state::before_vs_and_zwj:
        if (!is_extended_pictographic_gb11(code_point)) return finish();
        code_units_to_be_deleted_ += length_of(code_point) + 1 + last_seen_vs_code_units_;   // +1 for ZWJ
        last_seen_vs_code_units_ = 0;
        return move_to(state::before_zwj_emoji);
    case state::odd_numbered_ris:
        if (!is_regional_indicator(code_point)) return finish();
        code_units_to_be_deleted_ += 2;   // Code units of RIS
        return move_to(state::even_numbered_ris);
    case state::even_numbered_ris:
        if (!is_regional_indicator(code_point)) return finish();
        code_units_to_be_deleted_ -= 2;   // Code units of RIS
        return move_to(state::odd_numbered_ris);
    case state::before_tag_term:
        // After seeing CANCEL TAG, we expect tag sequence characters (UTS #51 emoji tag sequence).
        if (is_emoji_tag_sequence(code_point)) {
            code_units_to_be_deleted_ += length_of(code_point);
            return move_to(state::in_tag_sequence);
        }
        return finish();   // Invalid sequence - just delete the CANCEL TAG.
    case state::in_tag_sequence:
        if (is_emoji_tag_sequence(code_point)) {
            code_units_to_be_deleted_ += length_of(code_point);
            return stay();
        }
        // Found the tag_base (UTS #51 ED-14a).
        if (is_modifier(code_point)) {
            code_units_to_be_deleted_ += length_of(code_point);
            processing_tag_sequence_base_ = true;
            return move_to(state::before_emoji_modifier);
        }
        if (is_variation_selector(code_point)) {
            code_units_to_be_deleted_ += length_of(code_point);
            processing_tag_sequence_base_ = true;
            return move_to(state::before_vs);
        }
        if (is_extended_pictographic_gb11(code_point)) code_units_to_be_deleted_ += length_of(code_point);
        return finish();
    case state::finished:
        break;
    }
    return machine_state::invalid;
}

machine_state backspace_machine::tell_end_of_preceding_text() {
    if (trail_surrogate_ != 0) {
        ++code_units_to_be_deleted_;   // Unpaired trail surrogate. Removing broken surrogate.
        trail_surrogate_ = 0;
    }
    return machine_state::finished;
}

int backspace_machine::finalize_and_get_boundary_offset() {
    if (trail_surrogate_ != 0) {
        ++code_units_to_be_deleted_;
        trail_surrogate_ = 0;
    }
    if (state_ != state::finished) {
        last_seen_vs_code_units_ = 0;
        state_ = state::finished;
    }
    return -code_units_to_be_deleted_;
}

// ------------------------------------------------------------------------------ editing_utilities.cc
namespace {

template <typename Machine>
std::size_t find_next_boundary_offset(std::u16string_view str, std::size_t current) {
    Machine machine;
    machine_state state = machine_state::invalid;
    for (std::size_t i = current; i > 0; --i) {
        state = machine.feed_preceding_code_unit(str[i - 1]);
        if (state != machine_state::need_more_code_unit) break;
    }
    if (current == 0 || state == machine_state::need_more_code_unit) state = machine.tell_end_of_preceding_text();
    if (state == machine_state::finished) return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(current) + machine.finalize_and_get_boundary_offset());
    // need_following_code_unit: only the forward machine gets here.
    if constexpr (std::is_same_v<Machine, forward_grapheme_boundary_machine>) {
        const std::size_t length = str.size();
        for (std::size_t i = current; i < length; ++i) {
            state = machine.feed_following_code_unit(str[i]);
            if (state != machine_state::need_more_code_unit) break;
        }
    }
    return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(current) + machine.finalize_and_get_boundary_offset());
}

} // namespace

std::size_t previous_grapheme_boundary_of(std::u16string_view text, std::size_t current) {
    if (current <= 1) return current - 1;
    if (current > text.size()) return current - 1;
    return find_next_boundary_offset<backward_grapheme_boundary_machine>(text, current);
}

std::size_t previous_backward_deletion_offset_of(std::u16string_view text, std::size_t current) {
    if (current <= 1) return 0;
    // Blink DCHECK_LT(current - 1, text.length()).
    if (current - 1 >= text.size()) return current - 1;
    return find_next_boundary_offset<backspace_machine>(text, current);
}

std::size_t next_grapheme_boundary_of(std::u16string_view text, std::size_t current) {
    const std::size_t length = text.size();
    if (current >= length) return current + 1;
    if (current >= length - 1) return current + 1;
    return find_next_boundary_offset<forward_grapheme_boundary_machine>(text, current);
}

} // namespace aether::editing
