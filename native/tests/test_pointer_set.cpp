// T2.3: PointerSet da las mismas respuestas que std::unordered_set y no
// reserva memoria nueva al reutilizarse con el mismo numero de elementos.
#include "../src/rendering/general/pointer_set.h"
#include <cstdio>
#include <random>
#include <unordered_set>
#include <vector>

using aether::rendering::general::PointerSet;
static int failures=0,checks=0;
#define CHECK(c) do{++checks;if(!(c)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#c);}}while(0)

int main() {
 PointerSet set;
 CHECK(set.size()==0&&!set.contains(nullptr));
 CHECK(!set.insert(nullptr)&&set.size()==0);
 std::vector<int> storage(5000);
 std::mt19937 rng(7);
 for(int round=0;round<6;++round) {
  set.reset();
  std::unordered_set<const void*> ref;
  const int n=round==5?5000:300+round*700;
  bool same=true;
  for(int k=0;k<4*n;++k) {
   const void* p=&storage[rng()%unsigned(n)];
   const bool a=set.insert(p),b=ref.insert(p).second;
   if(a!=b)same=false;
  }
  CHECK(same);
  CHECK(set.size()==ref.size());
  bool all=true;
  for(const void* p:ref)if(!set.contains(p))all=false;
  CHECK(all);
  CHECK(!set.contains(&storage[0]+5000));
  CHECK(set.capacity()>=2*set.size());
 }
 // Reutilizar sin crecer: misma capacidad tras vaciar y volver a llenar.
 set.reset();
 for(int k=0;k<1000;++k)set.insert(&storage[std::size_t(k)]);
 const auto cap=set.capacity();
 for(int round=0;round<3;++round){set.reset();CHECK(set.size()==0&&!set.contains(&storage[1]));for(int k=0;k<1000;++k)set.insert(&storage[std::size_t(k)]);}
 CHECK(set.capacity()==cap&&set.size()==1000);
 std::printf("%d checks, %d failures\n",checks,failures);
 return failures?1:0;
}
