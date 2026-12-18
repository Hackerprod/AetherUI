// Cache de integrales de borde de sombras (software/shadow_axis_cache.h):
// acierto solo con la misma geometria bit a bit, valores devueltos intactos,
// desalojo de lo que el cuadro anterior no uso y presupuesto respetado.
#include "rendering/software/shadow_axis_cache.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); std::exit(1); } } while(0)
using aether::rendering::software::ShadowAxisCache;
using aether::rendering::software::ShadowAxisKey;
int main() {
 ShadowAxisCache c;
 const ShadowAxisKey k{3,9,3.0,8.5,4.0,8.0,5.0,7.0,1.75};
 std::vector<double> v{.1,.2,.3,.4,.5,.6},e{.0,.1,.2,.3,.4,.5};
 c.begin_frame();
 CHECK(c.find(k)==nullptr);
 c.store(k,v.data(),e.data(),v.size());
 const double* hit=c.find(k);CHECK(hit!=nullptr);
 for(std::size_t i=0;i<v.size();++i){CHECK(hit[i]==v[i]);CHECK(hit[v.size()+i]==e[i]);}
 // Cualquier campo distinto es otra clave, tambien un solo bit del desenfoque.
 ShadowAxisKey other=k;other.sigma=std::nextafter(k.sigma,2.0);CHECK(c.find(other)==nullptr);
 other=k;other.last=10;CHECK(c.find(other)==nullptr);
 other=k;other.el=-0.0;ShadowAxisKey zero=k;zero.el=0.0;
 c.store(zero,v.data(),e.data(),v.size());CHECK(c.find(other)==nullptr);CHECK(c.find(zero)!=nullptr);
 // Usada en el cuadro anterior: sigue. Sin usar durante un cuadro entero: sale.
 c.begin_frame();CHECK(c.find(k)!=nullptr);
 c.begin_frame();c.begin_frame();CHECK(c.find(k)==nullptr);CHECK(c.entries()==0);CHECK(c.bytes()==0);
 // Presupuesto: lo que no cabe no se guarda y no cuenta.
 const std::size_t n=ShadowAxisCache::budget_bytes/(2*sizeof(double))/3+1;
 std::vector<double> big(n,.5);
 c.begin_frame();
 for(int i=0;i<5;++i){ShadowAxisKey b=k;b.first=i;b.last=i+int(n);c.store(b,big.data(),big.data(),n);}
 CHECK(c.entries()==2);CHECK(c.bytes()<=ShadowAxisCache::budget_bytes);
 std::printf("cache de sombras: claves exactas, desalojo y presupuesto correctos\n");
 return 0;
}
