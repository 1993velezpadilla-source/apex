#pragma once
#include <cmath>
#include <array>
#include <algorithm>
namespace prismv2 {
struct Bell {
 double b0=1,b1=0,b2=0,a1=0,a2=0;
 std::array<double,2> z1{},z2{};
 void prepare(double sr,double hz,double q,double db) noexcept {
   hz=std::clamp(hz,10.0,sr*0.49); q=std::max(q,0.01);
   const double A=std::pow(10.0,db/40.0), w=6.283185307179586*hz/sr;
   const double alpha=std::sin(w)/(2*q), c=std::cos(w), d=1+alpha/A;
   b0=(1+alpha*A)/d; b1=-2*c/d; b2=(1-alpha*A)/d;
   a1=-2*c/d; a2=(1-alpha/A)/d;
   z1.fill(0); z2.fill(0);
 }
 float process(float x,unsigned ch) noexcept {
   const double y=b0*x+z1[ch];
   z1[ch]=b1*x-a1*y+z2[ch]; z2[ch]=b2*x-a2*y;
   return static_cast<float>(y);
 }
};
struct Core {
 std::array<Bell,24> bands{};
 unsigned active=0;
 void process(float* left,float* right,unsigned frames) noexcept {
   for(unsigned b=0;b<std::min(active,24u);++b)
     for(unsigned i=0;i<frames;++i) {
       left[i]=bands[b].process(left[i],0);
       right[i]=bands[b].process(right[i],1);
     }
 }
};
}
