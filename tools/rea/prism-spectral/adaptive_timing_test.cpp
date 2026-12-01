#include "ParametricEQSpectralBallistics.h"
#include <cassert>
#include <iostream>
#include <array>
using B=APEX::ParametricEQ::SpectralBallistics;
int main(){ long checks=0; for(double fs:{44100.,48000.,96000.,192000.}) for(double a:{.0005,.01,.1,5.}) for(double r:{.001,.1,1.,20.}) for(double f:{5.,20.,100.,1000.,8000.,20000.,fs/2}) for(double target:{-24.,-12.,0.,12.,24.}){auto b=B::prepare(256/fs,a,r); for(double start:{-24.,-12.,0.,12.,24.}){double s=start;for(int i=0;i<64;++i){bool attack=std::abs(target)>std::abs(s);double c=b.coefficient(target,s,f,attack);assert(std::isfinite(c)&&c>=0&&c<=1);double n=c*s+(1-c)*target;assert(std::isfinite(n)&&std::abs(n)<=24.000001&&std::abs(n-target)<=std::abs(s-target)+1e-12);s=n;++checks;}}}auto b=B::prepare(256./48000,.01,.1);assert(b.coefficient(-12,0,8000,true)<b.coefficient(-12,0,100,true));assert(b.coefficient(0,-12,8000,false)>b.coefficient(0,-1,8000,false));std::cout<<checks<<" bounded monotonic updates; frequency/urgency checks PASS\n";}
