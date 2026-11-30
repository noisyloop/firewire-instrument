#include "oscillator.hpp"
#include <cmath>
int main(){fwi::Oscillator o;if(o.next(12000,48000)!=0)return 1;if(std::abs(o.next(12000,48000)-1)>1e-6)return 2;if(o.next(1,0)!=0)return 3;for(int i=0;i<48000;++i){float s=o.next(440,48000);if(!std::isfinite(s)||std::abs(s)>1)return 4;}return 0;}
