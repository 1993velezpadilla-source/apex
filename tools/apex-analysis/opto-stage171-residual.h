#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
namespace apex::research::stage171 {
class Residual {
 static constexpr int R=8,S=24,N=R*S+1;
 std::array<double,N> h{};
 std::array<double,2*N> high{};
 std::array<std::array<double,S+1>,R> poly{};
 std::array<double,2*(S+1)> input{};
 std::array<double,S+1> delay{};
 int ip=0,hp=0,dp=0;
 static double i0(double x) noexcept {
  double s=1,t=1;for(int k=1;k<30;++k){t*=x*x/(4.*k*k);s+=t;}return s;
 }
 static double shape(double x) noexcept {
  const double a=std::abs(x);
  return a<=.65?0.:std::copysign(1.,x)*(.65+.15*std::tanh((a-.65)/.15)-a);
 }
public:
 static constexpr int latency=S;
 void prepare() noexcept {
  constexpr double pi=3.14159265358979323846;
  double sum=0;
  for(int j=0;j<N;++j){const double t=(j-(N-1)*.5)/R,u=2.*j/(N-1)-1.;
   h[j]=(t==0?1.:std::sin(pi*t)/(pi*t))*i0(5*std::sqrt(std::max(0.,1-u*u)))/i0(5.);sum+=h[j];}
  for(auto& v:h)v/=sum;
 for(int phase=0;phase<R;++phase)for(int j=phase,k=0;j<N;j+=R,++k)poly[phase][k]=h[j];
  reset();
 }
 void reset() noexcept {input.fill(0);high.fill(0);delay.fill(0);ip=hp=dp=0;}
 double process(double x,double blend=1.) noexcept {
  input[ip]=input[ip+S+1]=x;delay[dp]=x;
  const double dry=delay[(dp+1)%(S+1)];
  double y=0;
  for(int phase=0;phase<R;++phase){
   double u=0;int k=0;
   for(int j=phase;j<N;j+=R,++k)u+=poly[phase][k]*input[ip+S+1-k];
   high[hp]=high[hp+N]=shape(u*R);
   if(phase==0){for(int j=0;j<N;++j)y+=h[j]*high[hp+N-j];}
   if(++hp==N)hp=0;
  }
  if(++ip==S+1)ip=0;
  if(++dp==S+1)dp=0;
  return dry+blend*y;
 }
};
}
