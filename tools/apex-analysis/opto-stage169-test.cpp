#include "opto-stage169-residual.h"
#include <chrono>
#include <iostream>
#include <vector>
#include <cstdlib>
#include <iomanip>
using apex::research::stage169::Residual;
int main(){
 unsigned long long checks=0;
 auto check=[&](bool b){++checks;if(!b){std::cerr<<"FAIL "<<checks<<"\n";std::exit(1);}};
 constexpr double pi=3.14159265358979323846;
 for(int fs:{44100,48000,96000})for(double amp:{.1,.5,.8,1.4})for(int hz:{100,1000,7000,15000,19000}){
  Residual a,b,c;a.prepare();b.prepare();c.prepare();
  std::vector<double> x(8192),y(8192);
  for(size_t i=0;i<x.size();++i)x[i]=amp*std::sin(2*pi*hz*i/fs);
  for(size_t i=0;i<x.size();++i){y[i]=a.process(x[i]);check(std::isfinite(y[i]));check(c.process(x[i],0)==(i>=24?x[i-24]:0));}
  for(size_t i=0;i<x.size();i+=37)for(size_t j=i;j<std::min(i+37,x.size());++j)check(b.process(x[j])==y[j]);
  a.reset();for(size_t i=0;i<x.size();++i)check(a.process(x[i])==y[i]);
 }
 // Independent direct zero-stuffed convolution oracle with same analytic FIR.
 constexpr int N=193,R=8;
 auto i0=[](double x){double t=1,s=1;for(int k=1;k<30;++k){t*=x*x/(4.*k*k);s+=t;}return s;};
 std::vector<double> h(N),x(1024),u(x.size()*R),v(u.size());double sum=0;
 for(int j=0;j<N;++j){double t=(j-96.)/8.,q=(j-96.)/96.;h[j]=(t==0?1:std::sin(pi*t)/(pi*t))*i0(5*std::sqrt(1-q*q))/i0(5);sum+=h[j];}
 for(auto& z:h)z/=sum;
 for(size_t i=0;i<x.size();++i){x[i]=1.4*std::sin(.731*i)+.2*std::cos(.133*i);u[i*R]=x[i]*R;}
 for(size_t i=0;i<u.size();++i){double z=0;for(size_t j=0;j<h.size()&&j<=i;++j)z+=h[j]*u[i-j];double a=std::abs(z);v[i]=a<=.65?0:std::copysign(.65+.15*std::tanh((a-.65)/.15)-a,z);}
 Residual a;a.prepare();double maxerr=0;
 for(size_t i=0;i<x.size();++i){double z=0;for(size_t j=0;j<h.size()&&j<=i*R;++j)z+=h[j]*v[i*R-j];z+=i>=24?x[i-24]:0;double e=std::abs(a.process(x[i])-z);maxerr=std::max(maxerr,e);check(e<1e-12);}
 Residual l,r;l.prepare();r.prepare();for(int i=0;i<8192;++i){l.process(1.4*std::sin(.1*i));check(r.process(0)==0);}
 volatile double sink=0;auto start=std::chrono::steady_clock::now();for(int i=0;i<100000;++i){double z=1.4*std::sin(.13*i);sink+=l.process(z)+r.process(z);}
 double ns=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/100000;
 std::cout<<std::setprecision(12)<<"PASS "<<checks<<" checks max_oracle_error="<<maxerr<<" stereo_ns="<<ns<<" sink="<<sink<<"\n";
}
