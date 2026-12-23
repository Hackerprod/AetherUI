#include "truetype_raster.h"
#include "detail/raster_kernel.h"
namespace aether::rendering::text::truetype {
namespace {
struct LegacyRasterStorage {
 using Outline=truetype::Outline;using Font=FontInstance;using Result=RasterResult;using Output=RasterOutput;
 template<class T> auto vector()const{return std::vector<T>{};}
 auto bytes()const{return std::vector<std::uint8_t>{};}
 bool identity(const Outline& o,const Font& f)const{return f.source==o.source()&&f.source_hash==o.digest();}
 auto face_index(const Outline& o)const{return o.face_index();}
 auto mask(std::shared_ptr<const Font> f,std::uint32_t id,std::uint32_t flags,unsigned px,unsigned py,std::uint32_t w,std::uint32_t h,std::uint32_t stride,std::int32_t left,std::int32_t top,std::vector<std::uint8_t> bytes)const {
  return std::make_shared<const GlyphMaskA8>(std::move(f),id,flags,px,py,w,h,stride,left,top,std::move(bytes));
 }
 RasterError unexpected()const noexcept{return RasterError::numeric_failure;}
};
}
RasterResult rasterize(std::shared_ptr<const Outline> o,std::shared_ptr<const FontInstance> f,unsigned x,unsigned y,Cancellation* c,RasterWork* w,AggregateBudget* a) noexcept {
 return raster_kernel::rasterize_impl(LegacyRasterStorage{},std::move(o),std::move(f),x,y,c,w,a,nullptr);
}
RasterWindow raster_box(const Outline& o,const FontInstance& f,unsigned x,unsigned y) noexcept {
 const auto units=o.units_per_em();
 if(o.segments.empty()||units<16||units>16384||f.size_26_6<1||f.size_26_6>max_window_size_26_6)return {};
 const double scale=double(f.size_26_6)/(64*double(units)),skew=(f.raster_flags&q1_synthetic_oblique)?synthetic_oblique_skew:0.0;
 double minx=std::numeric_limits<double>::infinity(),miny=minx,maxx=-minx,maxy=-minx;
 // La misma cuenta que el nucleo.
 const auto bound=[&](Point p){
  const double dx=skew!=0?p.x-o.metrics.pp1+skew*p.y:p.x-o.metrics.pp1,px=dx*scale+double(x)/64,py=-p.y*scale+double(y)/64;
  minx=std::min(minx,px);maxx=std::max(maxx,px);miny=std::min(miny,py);maxy=std::max(maxy,py);
 };
 for(const auto& s:o.segments){bound(s.from);bound(s.to);if(s.kind==SegmentKind::quadratic)bound(s.control);}
 if(!(minx<maxx&&miny<maxy)||!(minx>-65536&&miny>-65536&&maxx<65536&&maxy<65536))return {};
 return {std::int32_t(std::floor(minx)),std::int32_t(std::floor(miny)),std::int32_t(std::ceil(maxx)),std::int32_t(std::ceil(maxy))};
}
RasterResult rasterize_window(std::shared_ptr<const Outline> o,std::shared_ptr<const FontInstance> f,unsigned x,unsigned y,RasterWindow window) noexcept {
 return raster_kernel::rasterize_impl(LegacyRasterStorage{},std::move(o),std::move(f),x,y,nullptr,nullptr,nullptr,nullptr,true,&window);
}
RasterResult rasterize_budgeted(std::shared_ptr<const Outline> o,std::shared_ptr<const FontInstance> f,unsigned x,unsigned y,AggregateBudget& a,AggregateBudget& m,Cancellation* c,RasterWork* w) noexcept {
 return raster_kernel::rasterize_impl(LegacyRasterStorage{},std::move(o),std::move(f),x,y,c,w,&a,&m);
}
RasterResult rasterize_document_budgeted(std::shared_ptr<const Outline> o,std::shared_ptr<const FontInstance> f,unsigned x,unsigned y,AggregateBudget& a,AggregateBudget& m,Cancellation* c,RasterWork* w) noexcept {
 return raster_kernel::rasterize_impl(LegacyRasterStorage{},std::move(o),std::move(f),x,y,c,w,&a,&m,true);
}

}
