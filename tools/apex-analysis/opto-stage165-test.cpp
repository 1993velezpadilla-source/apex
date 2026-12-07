#include "stage157-generated.h"
#include <array>
#include <complex>
#include <iostream>
#include <iomanip>
#include <cmath>
#include <algorithm>
#include <cstdlib>
using namespace APEX::Compressor;
using C=std::complex<double>;
struct Anchor{double pr;int hz;double level;bool limit;double h1,h2,h3;};
constexpr Anchor anchors[]={
{0,1000,-60,false,14.50,-119.61,-115.25},
{0,1000,-40,false,14.50,-71.98,-94.16},
{0,1000,-30,false,14.50,-62.27,-79.96},
{0,1000,-24,false,14.51,-56.44,-77.66},
{0,1000,-20,false,14.51,-52.69,-80.88},
{0,1000,-18,false,14.51,-50.87,-78.01},
{0,1000,-15,false,14.49,-49.48,-56.18},
{0,1000,-12,false,14.34,-57.95,-38.72},
{0,1000,-9,false,13.31,-39.45,-21.81},
{0,1000,-6,false,11.26,-28.72,-15.32},
{0,1000,-3,false,8.81,-26.27,-12.76},
{0,1000,-12,true,14.34,-57.95,-38.72},
{25,1000,-12,false,13.82,-57.27,-39.40},
{25,1000,-12,true,13.74,-55.93,-39.78},
{50,1000,-12,false,4.28,-50.47,-57.21},
{50,1000,-12,true,3.48,-51.23,-56.92},
{75,1000,-12,false,-8.80,-49.78,-55.52},
{75,1000,-12,true,-12.67,-53.63,-56.40},
{100,1000,-12,false,-14.50,-30.04,-43.80},
{100,1000,-12,true,-21.33,-36.66,-49.66},
{50,100,-12,false,2.82,-52.18,-37.19},
{0,100,-12,false,14.34,-58.00,-38.73},
{0,100,-6,false,11.26,-28.72,-15.33},
{50,5000,-12,false,5.37,-49.40,-67.69},
{0,5000,-12,false,14.39,-56.84,-38.44},
{0,5000,-6,false,11.27,-28.65,-15.30},
{50,10000,-12,false,7.28,-47.56,0},
{0,10000,-12,false,14.55,-53.99,0},
{0,10000,-6,false,11.31,-28.51,0}};
constexpr std::array<std::array<double,2>,5> policies{{{0,0},{10,18},{12,20},{14,22},{16,22}}};
double db(double x){return 20*std::log10(std::max(x,1e-15));}
int main(){
 constexpr int fs=48000;
 std::array<double,5> maxRegression{},sumSq{},worstIncrement{};
 std::array<int,5> regressions{},n{};
 int checks=0;
 for(const auto& a:anchors){
  Stage157OptoCandidate core;OptoParameters p;p.peakReduction=a.pr;p.gainDb=14.5;p.limit=a.limit;core.setParameters(p);core.prepare(fs);
  std::array<std::array<C,3>,5> bins{};
  double A=std::pow(10.,a.level/20.);
  for(int i=0;i<4*fs;++i){
   double t=6.283185307179586*i/fs;float x=float(A*std::sin(a.hz*t));core.process(&x,nullptr,1);
   if(!std::isfinite(x))return 1;
   ++checks;
   if(i<3*fs)continue;
   double mag=std::abs(double(x)),shaped=mag<=.65?x:std::copysign(.65+.15*std::tanh((mag-.65)/.15),double(x));
   for(size_t j=0;j<policies.size();++j){
    auto pol=policies[j];double u=pol[1]==0?0:std::clamp((14.5-pol[0])/(pol[1]-pol[0]),0.,1.);
    double y=x+u*u*(3-2*u)*(shaped-x);
    if(!std::isfinite(y))return 2;
    ++checks;
    for(int k=0;k<3;++k)if((k+1)*a.hz<fs/2)bins[j][k]+=y*std::polar(2./fs,-(k+1)*a.hz*t);
   }
  }
  std::array<double,3> reference{a.h1,a.h2,a.h3},base{};
  for(size_t j=0;j<policies.size();++j){
   auto f=std::abs(bins[j][0]);std::array<double,3> m{db(f/A),db(std::abs(bins[j][1])/f),db(std::abs(bins[j][2])/f)};
   if(j==0)base=m;
   std::cout<<"ANCHOR pr="<<a.pr<<" hz="<<a.hz<<" level="<<a.level<<" limit="<<a.limit<<" policy="<<j;
   for(int k=0;k<3;++k)if((k+1)*a.hz<fs/2){
    double e=std::abs(m[k]-reference[k]),delta=e-std::abs(base[k]-reference[k]);
    maxRegression[j]=std::max(maxRegression[j],delta);sumSq[j]+=e*e;++n[j];
    if(delta>.5)++regressions[j];
    worstIncrement[j]=std::max(worstIncrement[j],std::abs(m[k]-base[k]));
    std::cout<<" h"<<k+1<<"="<<m[k]<<" ref"<<k+1<<"="<<reference[k]<<" delta"<<k+1<<"="<<delta;
   }
   std::cout<<"\n";
  }
 }
 std::cout<<std::setprecision(10);
 for(size_t j=0;j<policies.size();++j)std::cout<<"SUMMARY policy="<<j<<" lo="<<policies[j][0]<<" hi="<<policies[j][1]<<" metrics="<<n[j]<<" rmse="<<std::sqrt(sumSq[j]/n[j])<<" worst_regression="<<maxRegression[j]<<" regressions_over_half_db="<<regressions[j]<<" max_change="<<worstIncrement[j]<<"\n";
 std::cout<<"PASS "<<checks<<" finite checks; diagnostic only, no promotion\n";
}
