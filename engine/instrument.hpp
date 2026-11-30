#pragma once
#include "granular.hpp"
#include "oscillator.hpp"
#include <array>
namespace fwi {
template<std::size_t N> class Instrument {
 Granular<N> grain; Oscillator osc,lfo; unsigned tick=0;
public:
 void capture(float x) noexcept {grain.capture(x);}
 std::array<float,8> next(double rate=48000) noexcept {
  if(!std::isfinite(rate)||rate<8000||rate>192000)return {};
  double m=lfo.next(.23,rate);
  if(tick++%2400==0)grain.trigger(.4+.3*m,1.+.4*m,static_cast<unsigned>(std::min<std::size_t>(N,4800)));
  float a=.15f*osc.next(110+2*m,rate), b=.5f*grain.next();
  std::array<float,8> out{};for(unsigned i=0;i<8;++i)out[i]=(i%2? a-b:a+b)*(.7f+.3f*float(i)/7);
  return out;
 }
};
}
