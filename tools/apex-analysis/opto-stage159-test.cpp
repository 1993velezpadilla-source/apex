#include "stage157-generated.h"
#include "stage143-generated.h"
#include <array>
#include <complex>
#include <iostream>
#include <iomanip>
#include <cstdlib>
using namespace APEX::Compressor;
using C=std::complex<double>;
constexpr double pi=3.14159265358979323846;
int checks=0,cases=0;
void check(bool b,const char* s){++checks;if(!b){std::cerr<<"FAIL "<<s<<"\n";std::exit(1);}}
double db(double x){return 20*std::log10(std::max(x,1e-15));}
int main(){
 std::cout<<std::setprecision(10);
 double worstFund=0,worstHarm=0,worstParity=0;
 for(int fs:{44100,48000,96000})for(bool limit:{false,true})for(double pr:{0.,25.,50.,75.,100.})for(int hz:{100,1000,5000})for(double level:{-30.,-15.,-12.,-9.}){
  OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.limit=limit;
  Stage143OptoCandidate a;Stage157OptoCandidate b;a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
  apex::research::stage157::AirShelf shelf;shelf.prepare(fs);
  std::array<C,3> x{},y{},z{};double A=std::pow(10.,level/20.);
  for(int i=0;i<2*fs;++i){
   double t=2*pi*i/fs;float u=float(A*std::sin(hz*t)),v=u;
   a.process(&u,nullptr,1);b.process(&v,nullptr,1);double ref=shelf.process(u);
   check(std::isfinite(v),"finite");check(a.getGainReductionDb()==b.getGainReductionDb(),"GR exact");
   worstParity=std::max(worstParity,std::abs(ref-double(v)));
   if(i>=fs)for(int k=0;k<3;++k){C e=std::polar(2./fs,-(k+1)*hz*t);x[k]+=double(u)*e;y[k]+=double(v)*e;z[k]+=ref*e;}
  }
  double f=db(std::abs(y[0])/std::max(std::abs(x[0]),1e-15));worstFund=std::max(worstFund,std::abs(f));check(std::abs(f)<.501,"fundamental shelf bound");
  if(hz<=1000)check(std::abs(f)<.001,"low fundamental preserved");
  for(int k=1;k<3;++k)if(std::abs(x[k])>1e-6){
   double d=db(std::abs(y[k])/std::abs(y[0]))-db(std::abs(x[k])/std::abs(x[0]));
   worstHarm=std::max(worstHarm,std::abs(d));check(std::abs(d)<.52,"harmonic change bounded");
   check(std::abs(y[k]-z[k])<2e-6,"harmonic offline parity");
  }
  if(fs==48000&&hz==1000&&pr==25&&level==-12){
   std::array<double,3> ref=limit?std::array<double,3>{13.74,-55.93,-39.78}:std::array<double,3>{13.82,-57.27,-39.40};
   std::cout<<"HISTORICAL mode="<<limit;
   for(int k=0;k<3;++k){double old=db(std::abs(x[k])/(k?std::abs(x[0]):A)),now=db(std::abs(y[k])/(k?std::abs(y[0]):A));std::cout<<" old"<<k<<"="<<old<<" new"<<k<<"="<<now<<" reference"<<k<<"="<<ref[k];check(std::abs(now-ref[k])<=std::abs(old-ref[k])+.02,"historical anchor no significant regression");}
   std::cout<<"\n";
  }
  ++cases;
 }
 check(worstParity<2e-6,"PCM parity");
 std::cout<<"SUMMARY cases="<<cases<<" maxFundamentalDeltaDb="<<worstFund<<" maxHarmonicDeltaDb="<<worstHarm<<" maxPcmError="<<worstParity<<"\nPASS "<<checks<<" checks; historical anchors only\n";
}
