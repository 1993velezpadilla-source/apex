#pragma once
#include <algorithm>
#include <cmath>
namespace apex::research::stage184 {
struct AirShelf {
 double b0=1,b1=0,b2=0,a1=0,a2=0,z1=0,z2=0;
 void prepare(double fs) noexcept {
  fs=std::isfinite(fs)&&fs>=8000?fs:48000;
  const double A=std::pow(10.,.7525926521773093/40.),w=2*3.14159265358979323846*std::min(11980.302605337392,.4*fs)/fs;
  const double c=std::cos(w),q=std::sin(w)*std::sqrt(2*A);
  const double a0=(A+1)-(A-1)*c+q;
  b0=A*((A+1)+(A-1)*c+q)/a0;
  b1=-2*A*((A-1)+(A+1)*c)/a0;
  b2=A*((A+1)+(A-1)*c-q)/a0;
  a1=2*((A-1)-(A+1)*c)/a0;
  a2=((A+1)-(A-1)*c-q)/a0;
  z1=z2=0;
 }
 double process(double x) noexcept {
  const double y=b0*x+z1;
  z1=b1*x-a1*y+z2;z2=b2*x-a2*y;
  if(std::abs(z1)<1e-25)z1=0;
  if(std::abs(z2)<1e-25)z2=0;
  return y;
 }
};
}
