#include "BrickwallPrototype.h"
#include <iostream>
#include <algorithm>
#include <cstdlib>
using namespace APEX::ParametricEQ::Experimental;
constexpr double pi=3.14159265358979323846;
static double db (const BrickwallCascade& c, double f, double fs) {
    auto q=std::polar(1.0,-2*pi*f/fs); std::complex<double> h=1;
    for(auto s:c) h*=(s.b0+s.b1*q+s.b2*q*q)/(1.0+s.a1*q+s.a2*q*q);
    return 20*std::log10(std::max(1e-20,std::abs(h)));
}
int main(){int checks=0, fails=0; double worstStop=-1000, worstPass=0, worstToneError=0;
 auto check=[&](bool ok){++checks;if(!ok)++fails;};
 for(double fs:{44100.,48000.,96000.,192000.}) for(double fc:{5.,20.,100.,1000.,8000.,0.45*fs}) for(bool hp:{false,true}){
   BrickwallCascade c{}; check(designBrickwall(hp,fs,fc,c));
   const double t=std::tan(pi*fc/fs); auto freq=[&](double r){return fs/pi*std::atan(t*(hp?1/r:r));};
   for(int i=0;i<=300;++i){ double v=db(c,freq(0.01+0.99*i/300),fs); worstPass=std::max(worstPass,std::abs(v));check(std::isfinite(v)&&v>=-0.002&&v<=0.102); }
   for(int i=0;i<=300;++i){ double v=db(c,freq(1.2+98.8*i/300),fs); worstStop=std::max(worstStop,v);check(std::isfinite(v)&&v<=-99.5); }
   if(fc>=100&&fc<=8000){for(double ratio:{0.5,1.5}){double f=freq(ratio),in=0,out=0;std::array<double,7> d1{},d2{};bool finite=true;const int warm=std::max(131072,static_cast<int>(24.0*fs/(2*pi*fc*0.00664)));for(int i=0;i<warm+131072;++i){double x=std::sin(2*pi*f*i/fs),y=x;for(size_t j=0;j<c.size();++j){auto s=c[j];double v=s.b0*y+d1[j];d1[j]=s.b1*y-s.a1*v+d2[j];d2[j]=s.b2*y-s.a2*v;y=v;} finite &= std::isfinite(y);if(i>=warm){in+=x*x;out+=y*y;}}check(finite);double measured=20*std::log10(std::sqrt(out/in));double error=std::abs(measured-db(c,f,fs));worstToneError=std::max(worstToneError,error);if(error>=0.1) std::cout<<"tone fail "<<fs<<" "<<fc<<" "<<hp<<" "<<ratio<<" measured="<<measured<<" target="<<db(c,f,fs)<<" error="<<error<<"\n";check(error<0.1);}}
 }
 BrickwallCascade c{};check(!designBrickwall(false,48000,24000,c));check(!designBrickwall(true,48000,0,c));check(!designBrickwall(true,0,100,c));
 std::cout<<"checks="<<checks<<" failures="<<fails<<" worstStopDb="<<worstStop<<" worstPassAbsDb="<<worstPass<<" worstToneErrorDb="<<worstToneError<<'\n';return fails?1:0;
}
