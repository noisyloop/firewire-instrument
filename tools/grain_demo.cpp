#include "instrument.hpp"
#include "simulated.hpp"
#include <fstream>
#include <cstdint>
#include <cmath>
static void le(std::ostream& o,uint32_t v,int n){for(int i=0;i<n;++i)o.put(static_cast<char>((v>>(8*i))&255));}
int main(){
 constexpr int rate=48000,frames=rate*8,bytes=frames*4;
 std::ofstream o("grain_demo.wav",std::ios::binary);if(!o)return 1;
 o.write("RIFF",4);le(o,36+bytes,4);o.write("WAVEfmt ",8);le(o,16,4);le(o,1,2);le(o,2,2);le(o,rate,4);le(o,rate*4,4);le(o,4,2);le(o,16,2);o.write("data",4);le(o,bytes,4);
 static fwi::Instrument<48000> inst;fwi::SimulatedBackend backend{fwi::Model::fw410};
 for(int i=0;i<frames;++i){double t=double(i)/rate;inst.capture(static_cast<float>(.4*std::sin(6.283185307179586*(220*t+3*t*t))));backend.write(inst.next(rate));double env=std::clamp(std::min(t,8-t)*4,0.,1.);for(int c=0;c<2;++c)le(o,static_cast<uint16_t>(static_cast<int16_t>(std::lround(backend.outputs[c]*env*32767))),2);}
 o.close();return o?0:1;
}
