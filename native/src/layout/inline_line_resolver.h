#pragma once
#include <limits>

#include <aether/aether.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>
#include <memory_resource>

// Operation-local, pure line decisions. The caller owns text, style snapshots,
// owners and boxes; this class never measures text or invokes external code.
// Physical advances stay intact. Hanging determines alignment and the caller's private scroll proxy.
enum class inline_line_end { soft, forced, paragraph_end };
struct inline_line_metrics {
    float width = 0.f, height = 0.f, baseline = 0.f;
    bool text = true;
    bool whitespace = false;
    int32_t white_space = AETHER_WHITE_SPACE_NORMAL;
    bool aligned = false; // atomic inline box aligned on the baseline (LH-02): baseline = ascent above its margin-box top
};
struct inline_line_summary {
    float physical_width = 0.f, hanging_width = 0.f, alignment_width = 0.f;
    float height = 0.f, ascent = 0.f;
    size_t justify_begin = 0, justify_end = 0;
};
// LAYOUT-FIT-EPS: Chrome (LayoutNG) breaks a line when the text, ceiled to 1/64 px (LayoutUnit), is more than ONE unit
// wider than the available width floored to 1/64 px: a box of width S - 1/64 still holds a text of width S, S - 3/128
// wraps (measured in Chrome 159 for blocks, shrink-to-fit inline-blocks, inline-flex chips, buttons, break-word runs,
// hyphen atoms and text-overflow:ellipsis). line_fit_limit(available) is the largest width that still fits and
// `width <= line_fit_limit(available)` replaces `width <= available` at every soft-wrap decision. The `noise` term
// (1/8192 px or 1e-6 relative) absorbs float32 summation / content<->border box round trips: a shrink-to-fit box used to
// come out one ulp narrower than its own text and wrapped its last word.
// Multi-run limit: Chrome ceils EACH text item to 1/64 and sums the ceils; the engine compares the real sum, so with n
// text items on a line it can be up to (n-1)/64 px more lenient than Chrome (measured 0.04 to 0.05 px for 5 to 6 runs).
// Not fixable without per-item snapping of the measured widths. flex-wrap line breaking has NO such slack in Chrome and
// does not use this helper.
inline float line_fit_limit(float available) {
    if (!std::isfinite(available)) return available;   // measuring passes use infinity; NaN never fits
    const double noise = std::max(1.0 / 8192.0, std::fabs(static_cast<double>(available)) * 1e-6);
    return static_cast<float>(std::floor((static_cast<double>(available) + noise) * 64.0) / 64.0 + 1.0 / 64.0 + noise);
}
class inline_line_resolver {
    float available_, fit_limit_, minimum_, physical_ = 0.f, height_, ascent_ = 0.f, descent_ = -std::numeric_limits<float>::infinity();
    float strut_ascent_ = std::numeric_limits<float>::quiet_NaN();
    std::pmr::vector<inline_line_metrics> fragments_;
public:
    inline_line_resolver(float available, float minimum,std::pmr::memory_resource* resource=std::pmr::get_default_resource(),
                         float strut_ascent = std::numeric_limits<float>::quiet_NaN())
        : available_(available), fit_limit_(line_fit_limit(available)), minimum_(minimum), height_(minimum),strut_ascent_(strut_ascent),fragments_(resource) { reset(); }
    bool empty() const { return fragments_.empty(); }
    float physical_width() const { return physical_; }
    bool needs_break(float unit_width, bool opportunity) const {
        return opportunity && !empty() && physical_ + unit_width > fit_limit_;
    }
    void append(inline_line_metrics fragment) {
        const float next = physical_ + fragment.width;
        if (!std::isfinite(next)) throw std::overflow_error("Non-finite inline advance");
        fragments_.push_back(fragment);
        physical_ = next;
        height_ = std::max(height_, fragment.height);
        if (fragment.text || fragment.aligned) {
            ascent_ = std::max(ascent_, fragment.baseline);
            descent_ = std::max(descent_, fragment.height - fragment.baseline);
        }
    }
    // LH-02b: an inline box's strut (it adds no fragment, so an otherwise empty line stays empty).
    void extend(float ascent, float descent) {
        ascent_ = std::max(ascent_, ascent);
        descent_ = std::max(descent_, descent);
    }
    inline_line_summary close(inline_line_end end) const {
        inline_line_summary out;
        out.physical_width = physical_;
        out.height = std::max(height_, ascent_ + descent_);
        out.ascent = ascent_;
        out.justify_end = fragments_.size();
        while (out.justify_begin < out.justify_end && fragments_[out.justify_begin].whitespace)
            ++out.justify_begin;
        while (out.justify_end > out.justify_begin && fragments_[out.justify_end - 1].whitespace)
            --out.justify_end;
        float edge = physical_;
        for (auto it = fragments_.rbegin(); it != fragments_.rend(); ++it) {
            if (!it->text || !it->whitespace || it->white_space != AETHER_WHITE_SPACE_PRE_WRAP) break;
            const float hanging = end == inline_line_end::soft ? it->width :
                std::min(it->width, std::max(0.f, edge - available_));
            out.hanging_width += hanging;
            edge -= it->width;
            if (hanging < it->width) break;
        }
        // Compute A from its retained prefix, never P-H: a very large tail
        // can round P and H to the same float and erase a small real word.
        // P and the fit decisions deliberately retain their physical domain.
        size_t suffix_begin = fragments_.size();
        while (suffix_begin > 0) {
            const auto& fragment = fragments_[suffix_begin - 1];
            if (!fragment.text || !fragment.whitespace ||
                fragment.white_space != AETHER_WHITE_SPACE_PRE_WRAP) break;
            --suffix_begin;
        }
        out.alignment_width = physical_;
        if (suffix_begin < fragments_.size()) {
            float prefix = 0.f;
            for (size_t i = 0; i < suffix_begin; ++i) prefix += fragments_[i].width;
            out.alignment_width = end == inline_line_end::soft ? prefix :
                std::max(prefix, std::min(physical_, available_));
        }
        return out;
    }
    void reset() {
        fragments_.clear(); physical_ = 0.f; height_ = minimum_; ascent_ = 0.f; descent_ = -std::numeric_limits<float>::infinity();
        if (std::isfinite(strut_ascent_)) { ascent_ = strut_ascent_; descent_ = minimum_ - strut_ascent_; }
    }
};
