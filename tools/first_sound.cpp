#include "oscillator.hpp"
#include <fstream>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include <iostream>
static void le(std::ostream& o, uint32_t v, int n){for(int i=0;i<n;++i)o.put(static_cast<char>((v>>(8*i))&255));}
int main(){
 constexpr int rate=48000, frames=rate*4, bytes=frames*2;
 std::ofstream o("first_sound.wav",std::ios::binary); if(!o)return 1;
 o.write("RIFF",4);le(o,36+bytes,4);o.write("WAVEfmt ",8);le(o,16,4);le(o,1,2);le(o,1,2);le(o,rate,4);le(o,rate*2,4);le(o,2,2);le(o,16,2);o.write("data",4);le(o,bytes,4);
 fwi::Oscillator a,b,lfo;
 for(int i=0;i<frames;++i){double t=double(i)/rate;double env=std::clamp(std::min(t,4-t)*4,0.0,1.0);double mod=lfo.next(0.35,rate);double x=env*(0.12*a.next(110+2*mod,rate)+0.07*b.next(165,rate));le(o,static_cast<uint16_t>(static_cast<int16_t>(std::lround(x*32767))),2);}
 o.close();if(!o)return 1;std::cout<<"Wrote first_sound.wav\n";
}
