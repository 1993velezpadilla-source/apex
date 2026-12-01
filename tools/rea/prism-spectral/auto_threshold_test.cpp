#include "ParametricEQSpectralAutoThreshold.h"
#include <cassert>
#include <iostream>
using A=APEX::ParametricEQ::SpectralAutoThreshold;
int main(){int checks=0; for(double fs:{44100.,48000.,96000.,192000.}) for(double range:{-24.,-12.,0.,12.,24.}){double rise=exp(-256/(fs*A::riseSeconds)),fall=exp(-256/(fs*A::fallSeconds));float b=A::uninitialised; auto step=[&](double x){double y=A::advance(b,x,0,range,rise,fall);assert(std::isfinite(y)&&std::abs(y)<=std::abs(range));++checks;return y;};assert(step(-144)==0&&b==A::uninitialised);assert(step(-40)==0);for(int i=0;i<1000;++i)assert(std::abs(step(-40))<1e-8);double onset=step(range>=0?-20:-60);if(range!=0)assert(std::abs(onset)>std::abs(range)*.9);for(int i=0;i<10000;++i)step(range>=0?-20:-60);assert(std::abs(step(range>=0?-20:-60))<.001);assert(step(-144)==0); }std::cout<<checks<<" bounded finite samples, all assertions passed\n";}
