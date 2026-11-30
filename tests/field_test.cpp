#include "lockin.hpp"
#include <cmath>
int main(){
 fwi::LockIn d(12000,48000);
 for(int i=0;i<480;++i)d.push(.02*std::cos(fwi::tau*i/4+.3)+.1*std::sin(fwi::tau*i/48));
 auto r=d.finish();if(std::abs(r.amplitude()-.02)>1e-8||std::abs(r.phase()-.3)>1e-8)return 1;
 fwi::Motion m;if(m.update(.01,.01)!=0||std::abs(m.update(.02,.01)-1)>1e-8||m.update(.01,.01)>=0)return 2;
 return 0;
}
