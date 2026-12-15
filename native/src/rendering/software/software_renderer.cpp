#include "software_renderer.h"
#include "render_kernel.h"
namespace aether::rendering::software {
namespace {
struct LegacyRenderStorage {
 using Store=FrameStore;using PreparedFrame=prep::PreparedFrame;using Mask=text::GlyphMaskA8;using Font=text::FontInstance;using Text=prep::Text;using Gradient=prep::LinearGradientFill;
 template<class T> auto vector()const{return std::vector<T>{};}
 template<class K,class V> auto map()const{return std::map<K,V>{};}
 template<class K> auto set()const{return std::set<K>{};}
 auto layers(std::size_t n)const{return std::vector<std::vector<std::uint8_t>>(n);}
 bool valid_mask(const Mask&)const noexcept{return true;}
 std::size_t mask_metadata()const noexcept{return sizeof(text::GlyphMaskA8)+256;}
 std::size_t font_bytes(const Font& f)const noexcept{return f.byte_view().size();}
 [[noreturn]] Result unexpected(std::size_t,std::uint64_t)const noexcept{std::terminate();}
};
}
Result render(FrameStore& store,const prep::PreparedFrame& frame,prep::Cancellation* cancel) noexcept {
 return render_kernel::render_impl(LegacyRenderStorage{},store,frame,nullptr,cancel);
}
resolved::BackendCapabilities capabilities() noexcept {return render_kernel::cpu_capabilities;}
Result render(FrameStore& store,const prep::PreparedFrame& frame,const resolved::BackendCapabilities& caps,prep::Cancellation* cancel) noexcept {
 return render_kernel::render_impl(LegacyRenderStorage{},store,frame,nullptr,cancel,&caps);
}
Result render_a8(FrameStore& store,const prep::PreparedFrame& frame,
 std::span<const std::shared_ptr<const text::GlyphMaskA8>> masks,prep::Cancellation* cancel) noexcept {
 // Ciclo 17 (K2, §1.3): la ruta de produccion usa FractionalRectA8Clip.
 // Neutra a geometria integral (byte-identica, test_interaction_owned_raster
 // :85-86) y exacta a geometria fraccionaria (:32, :87-93). render() (ruta
 // display-list, dpi 1) queda en IntegerA8Clip.
 return render_kernel::render_impl<render_kernel::FractionalRectA8Clip>(LegacyRenderStorage{},store,frame,&masks,cancel);
}
namespace {
struct GeneralRenderStorage : LegacyRenderStorage {
 using general_text=void;
 bool reference{};
 std::uint64_t identity{};
 bool reference_raster()const noexcept{return reference;}
 std::uint64_t frame_identity()const noexcept{return identity;}
 std::uint64_t previous{};
 std::uint64_t previous_identity()const noexcept{return previous;}
};
}
Result render_general(FrameStore& store,const prep::PreparedFrame& frame,
 std::span<const std::shared_ptr<const text::GlyphMaskA8>> masks,prep::Cancellation* cancel,bool reference,std::uint64_t frame_identity,
 std::uint64_t previous_identity) noexcept {
 GeneralRenderStorage storage;storage.reference=reference;storage.identity=reference?0:frame_identity;storage.previous=reference?0:previous_identity;
 return render_kernel::render_impl<render_kernel::FractionalRectA8Clip>(storage,store,frame,&masks,cancel);
}
}
