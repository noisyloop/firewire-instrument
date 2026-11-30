#pragma once
#include <cmath>
namespace fwi {
constexpr double tau=6.283185307179586;
struct Reading {double i=0,q=0; double amplitude()const{return std::hypot(i,q);} double phase()const{return std::atan2(q,i);}};
class LockIn {
 double phase=0,step=0,i=0,q=0; unsigned n=0;
public:
 LockIn(double hz,double rate):step(std::isfinite(hz)&&std::isfinite(rate)&&rate>0&&hz>0&&hz<rate/2?hz/rate:0){}
 double reference()const{return std::cos(tau*phase);}
 void push(double sample){if(!std::isfinite(sample))sample=0;i+=sample*reference();q-=sample*std::sin(tau*phase);++n;phase+=step;phase-=std::floor(phase);}
 Reading finish(){Reading r=n&&step>0?Reading{2*i/n,2*q/n}:Reading{};i=q=0;n=0;return r;}
};
class Motion {
 double previous=0; bool ready=false;
public:
 double update(double amplitude,double seconds){if(!std::isfinite(amplitude)||!std::isfinite(seconds)||seconds<=0)return 0;double v=ready?(amplitude-previous)/seconds:0;previous=amplitude;ready=true;return v;}
};
}
