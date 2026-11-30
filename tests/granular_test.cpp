#include "instrument.hpp"
#include "simulated.hpp"
#include <cmath>
int main(){
 fwi::Granular<128> g;if(g.trigger(0,1,64))return 1;
 for(int i=0;i<128;++i)g.capture(1);
 if(!g.trigger(.5,-1,64))return 2;
 float peak=0;for(int i=0;i<64;++i){float x=g.next();if(!std::isfinite(x)||std::abs(x)>1)return 3;peak=std::max(peak,x);}
 if(peak<.1||g.next()!=0)return 4;
 fwi::Instrument<8192> inst;fwi::SimulatedBackend b{fwi::Model::fw1814};
 for(int i=0;i<16000;++i){inst.capture(static_cast<float>(std::sin(i*.03)));b.write(inst.next());for(float x:b.outputs)if(!std::isfinite(x)||std::abs(x)>1)return 5;}
 if(b.output_count()!=4||b.outputs[4]!=0)return 6;
 return 0;
}
