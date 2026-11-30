#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
namespace fwi {
template<std::size_t N> class Granular {
 static_assert(N>=2);
 std::array<float,N> samples{};
 std::size_t write=0, count=0;
 struct Grain {double pos=0, speed=1; unsigned age=0,length=0;};
 std::array<Grain,8> grains{};
public:
 void capture(float x) noexcept {samples[write]=std::isfinite(x)?std::clamp(x,-1.f,1.f):0.f;write=(write+1)%N;count=std::min(count+1,N);}
 std::size_t size() const noexcept{return count;}
 bool trigger(double offset,double speed,unsigned length) noexcept {
  if(count<2||!std::isfinite(offset)||!std::isfinite(speed)||std::abs(speed)>8||length<2||length>N)return false;
  for(auto& g:grains){
   if(g.age>=g.length){
    g={double((write+N-count)%N)+std::clamp(offset,0.,1.)*double(count-1),speed,0,length};
    return true;
   }
  }
  return false;
 }
 float next() noexcept {
  double sum=0;
  for(auto& g:grains)if(g.age<g.length){
   double p=g.pos-std::floor(g.pos/double(N))*double(N);auto i=static_cast<std::size_t>(p);double frac=p-double(i);
   double env=0.5-0.5*std::cos(6.283185307179586*double(g.age)/double(g.length-1));
   sum+=env*(samples[i]*(1-frac)+samples[(i+1)%N]*frac);g.pos+=g.speed;++g.age;
  }
  return static_cast<float>(std::clamp(sum/8.,-1.,1.));
 }
};
}
