#pragma once
#include "opto-stage171-residual.h"
namespace apex::research::stage175 {
class Stereo {
 stage171::Residual l,r;
 std::array<double,25> weights{};
 int pos=0;
 double weight=0,alpha=0;
 static double target(double gain) noexcept {double t=std::clamp((gain-16.)/6.,0.,1.);return t*t*(3-2*t);}
public:
 void prepare(double fs,double gain) noexcept {l.prepare();r.prepare();alpha=-std::expm1(-1./(.005*fs));weight=target(gain);weights.fill(weight);pos=0;}
 void process(double& a,double& b,double gain,bool enabled=true) noexcept {
  weight+=alpha*((enabled?target(gain):0.)-weight);
  weights[pos]=weight;const double w=weights[(pos+1)%25];if(++pos==25)pos=0;
  a=l.process(a,w);b=r.process(b,w);
 }
};
}
