#include "native_frame.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <utility>

namespace aether::rendering {
namespace {
bool valid(Viewport v) noexcept {
    return v.width >= 0 && v.height >= 0 && v.width <= 8192 && v.height <= 8192 &&
        std::isfinite(v.dpi) && v.dpi > 0 &&
        std::uint64_t(v.width) * std::uint64_t(v.height) * 4 <= 64ULL * 1024 * 1024;
}
}
FrameStore::FrameStore(AllocationHook hook) : before_allocation_(std::move(hook)) {}
FrameStatus FrameStore::thread_status() const noexcept {
    return owner_ == std::this_thread::get_id() ? FrameStatus::ok : FrameStatus::wrong_thread;
}
FrameStatus FrameStore::current_viewport(Viewport& out) const noexcept {
    if (thread_status() != FrameStatus::ok) return FrameStatus::wrong_thread;
    out = viewport_; return FrameStatus::ok;
}
FrameStatus FrameStore::resize(Viewport v) noexcept {
    if (thread_status() != FrameStatus::ok) return FrameStatus::wrong_thread;
    if (!valid(v)) return FrameStatus::invalid_viewport;
    viewport_ = v;
    if (spare_.size() != std::size_t(v.width) * std::size_t(v.height) * 4) { spare_ = {}; spare_sequence_ = 0; }
    candidate_.reset(); active_ = 0;
    return FrameStatus::ok;
}
FrameStatus FrameStore::prepare(Token& out) noexcept { return prepare_frame(out, true); }
FrameStatus FrameStore::prepare_for_overwrite(Token& out) noexcept { return prepare_frame(out, false); }
FrameStatus FrameStore::prepare_for_overwrite(Token& out, std::uint64_t& holds) noexcept { holds = 0; return prepare_frame(out, false, &holds); }
FrameStatus FrameStore::prepare_frame(Token& out, bool clear, std::uint64_t* holds) noexcept {
    if (thread_status() != FrameStatus::ok) return FrameStatus::wrong_thread;
    if (!viewport_.width || !viewport_.height) return FrameStatus::suspended;
    if (issued_ == std::numeric_limits<std::uint64_t>::max()) return FrameStatus::exhausted;
    try {
        Frame next;
        next.viewport = viewport_;
        next.stride = std::size_t(viewport_.width) * 4;
        const std::size_t bytes = next.stride * std::size_t(viewport_.height);
        if (spare_.size() == bytes) {
            next.pixels = std::move(spare_);
            spare_ = {};
            if (clear) std::fill(next.pixels.begin(), next.pixels.end(), std::uint8_t(0));
            else if (holds) *holds = spare_sequence_;
            spare_sequence_ = 0;
        } else {
            spare_ = {};
            spare_sequence_ = 0;
            if (before_allocation_) before_allocation_();
            next.pixels.resize(bytes);
        }
        candidate_ = std::move(next);
        active_ = ++issued_;
        out = Token(this, active_);
        return FrameStatus::ok;
    } catch (const std::bad_alloc&) { return FrameStatus::allocation_failed; }
}
FrameStatus FrameStore::candidate(Token token, std::span<std::uint8_t>& out) noexcept {
    if (thread_status() != FrameStatus::ok) return FrameStatus::wrong_thread;
    if (!active_ || (token.owner_ != this || token.serial_ != active_) || !candidate_) return FrameStatus::stale_token;
    out = candidate_->pixels; return FrameStatus::ok;
}
FrameStatus FrameStore::commit(Token token) noexcept {
    if (thread_status() != FrameStatus::ok) return FrameStatus::wrong_thread;
    if (!active_ || (token.owner_ != this || token.serial_ != active_) || !candidate_) return FrameStatus::stale_token;
    if (sequence_ == std::numeric_limits<std::uint64_t>::max()) return FrameStatus::exhausted;
    candidate_->sequence = ++sequence_;
    if (confirmed_) { spare_ = std::move(confirmed_->pixels); spare_sequence_ = confirmed_->sequence; }
    else spare_sequence_ = 0;
    confirmed_ = std::move(candidate_);
    candidate_.reset(); active_ = 0;
    return FrameStatus::ok;
}
FrameStatus FrameStore::discard(Token token) noexcept {
    if (thread_status() != FrameStatus::ok) return FrameStatus::wrong_thread;
    if (!active_ || (token.owner_ != this || token.serial_ != active_) || !candidate_) return FrameStatus::stale_token;
    spare_ = std::move(candidate_->pixels); spare_sequence_ = 0;
    candidate_.reset(); active_ = 0; return FrameStatus::ok;
}
FrameStatus FrameStore::confirmed_view(std::span<const std::uint8_t>& pixels, Viewport& viewport, std::uint64_t& sequence) const noexcept {
    if (thread_status() != FrameStatus::ok) return FrameStatus::wrong_thread;
    if (!confirmed_) { pixels = {}; viewport = {}; sequence = 0; return FrameStatus::ok; }
    pixels = confirmed_->pixels; viewport = confirmed_->viewport; sequence = confirmed_->sequence;
    return FrameStatus::ok;
}
FrameStatus FrameStore::copy_confirmed(std::optional<Frame>& out) const noexcept {
    if (thread_status() != FrameStatus::ok) return FrameStatus::wrong_thread;
    try {
        if (confirmed_ && before_allocation_) before_allocation_();
        auto copy = confirmed_;
        out = std::move(copy);
        return FrameStatus::ok;
    } catch (const std::bad_alloc&) { return FrameStatus::allocation_failed; }
}
} // namespace aether::rendering
