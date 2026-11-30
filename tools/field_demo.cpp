#include "lockin.hpp"
#include <iostream>
int main(){
 constexpr double rate=48000,hz=12000;constexpr int block=480;
 fwi::LockIn detector(hz,rate);fwi::Motion motion;
 std::cout<<"seconds,amplitude,phase,coupling_rate\n";
 for(int b=0;b<400;++b){
 double t=b*block/rate,a=.001+.0005*std::sin(fwi::tau*.5*t);
 for(int j=0;j<block;++j){double s=(b*block+j)/rate;detector.push(a*detector.reference()+.01*std::sin(fwi::tau*1000*s));}
 auto r=detector.finish();std::cout<<t<<','<<r.amplitude()<<','<<r.phase()<<','<<motion.update(r.amplitude(),block/rate)<<'\n';
 }
}
