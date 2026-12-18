#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <thread>
#include <span>
#include <vector>

namespace aether::rendering {
enum class FrameStatus { ok, invalid_viewport, suspended, allocation_failed,
    wrong_thread, stale_token, exhausted };
struct Viewport { int width{}; int height{}; float dpi{1}; };
struct Frame {
    Viewport viewport{};
    std::size_t stride{};
    std::uint64_t sequence{};
    std::vector<std::uint8_t> pixels;
};
// Datos que el render conserva entre cuadros para una superficie: las
// integrales de borde de las sombras, la ultima lista preparada y su plan de
// dibujo. No forman
// parte del cuadro: perderlos solo obliga a recalcular. Provisional hasta el
// gestor de recursos de T1.6.
struct RasterCacheSlot { virtual ~RasterCacheSlot() = default; };
enum class CacheSlot : unsigned { shadow_axes = 0, prepared_list = 1, frame_plan = 2, count = 3 };
// An owning copy of pixels in top-down premultiplied BGRA8. DPI does not
// multiply the physical dimensions. The caller must preserve this format.
class FrameStore {
public:
    class Token {
        friend class FrameStore;
        const FrameStore* owner_{};
        std::uint64_t serial_{};
        Token(const FrameStore* owner, std::uint64_t serial) : owner_(owner), serial_(serial) {}
    public:
        Token() = default;
    };
    // Internal test hook invoked immediately before pixel allocation. May throw
    // bad_alloc; it must not call this store or throw other exception types.
    using AllocationHook = std::function<void()>;
    explicit FrameStore(AllocationHook hook = {});
    FrameStore(const FrameStore&) = delete;
    FrameStore& operator=(const FrameStore&) = delete;
    FrameStore(FrameStore&&) = delete;
    FrameStore& operator=(FrameStore&&) = delete;
    FrameStatus current_viewport(Viewport& out) const noexcept;
    FrameStatus resize(Viewport viewport) noexcept;
    // The candidate starts fully transparent (all bytes zero).
    FrameStatus prepare(Token& out) noexcept;
    // Same as prepare, but the candidate's bytes are unspecified: it may reuse
    // the pixels of a frame that was replaced or discarded. The caller must
    // write every byte before commit. Avoids allocating and clearing a frame
    // that the caller clears or overwrites anyway.
    FrameStatus prepare_for_overwrite(Token& out) noexcept;
    // Igual, y dice que pixeles trae el candidato (T2.5, edad del bufer): la
    // secuencia del cuadro confirmado que los tenia cuando fue sustituido, o 0 si
    // no se sabe (bufer nuevo, candidato descartado o cambio de tamano).
    FrameStatus prepare_for_overwrite(Token& out, std::uint64_t& holds) noexcept;
    FrameStatus commit(Token token) noexcept;
    FrameStatus discard(Token token) noexcept;
    FrameStatus copy_confirmed(std::optional<Frame>& out) const noexcept;
    // Vista sin copia del cuadro confirmado (vacia si no hay). Caduca como los
    // pixeles prestados: en el siguiente prepare/resize/commit/discard.
    FrameStatus confirmed_view(std::span<const std::uint8_t>& pixels, Viewport& viewport, std::uint64_t& sequence) const noexcept;
    // Tokens are scoped to this store and its lifetime. Do not use after
    // destruction (including address reuse). Foreign live-store tokens reject.
    // Borrowed pixels expire on the next successful prepare/resize/commit/
    // discard, or destruction. Never retain aliases after commit.
    FrameStatus candidate(Token token, std::span<std::uint8_t>& out) noexcept;
    // Same thread as the store. Null until the rasterizer installs one.
    RasterCacheSlot* raster_cache(CacheSlot slot) noexcept { return raster_cache_[unsigned(slot)].get(); }
    void set_raster_cache(CacheSlot slot, std::unique_ptr<RasterCacheSlot> cache) noexcept { raster_cache_[unsigned(slot)] = std::move(cache); }
private:
    friend struct FrameStoreTestAccess;
    FrameStatus thread_status() const noexcept;
    FrameStatus prepare_frame(Token& out, bool clear, std::uint64_t* holds = nullptr) noexcept;
    std::thread::id owner_{std::this_thread::get_id()};
    Viewport viewport_{};
    std::optional<Frame> candidate_, confirmed_;
    // Pixels of the last replaced confirmed frame or discarded candidate, kept
    // for the next prepare while the viewport size does not change. Never
    // aliased by a live borrow: borrows expire on commit and discard.
    std::vector<std::uint8_t> spare_;
    std::uint64_t spare_sequence_{}; // cuadro confirmado cuyos pixeles hay en spare_, o 0
    std::uint64_t issued_{}, active_{};
    std::uint64_t sequence_{};
    AllocationHook before_allocation_;
    std::unique_ptr<RasterCacheSlot> raster_cache_[unsigned(CacheSlot::count)];
};
} // namespace aether::rendering
