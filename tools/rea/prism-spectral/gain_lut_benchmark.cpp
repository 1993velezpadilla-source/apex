#include <array>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <iostream>
#include <iomanip>
#include <random>
#include <vector>
#include <limits>
#include <cstdlib>
#include "ParametricEQSpectralGainTable.h"
using GainTable = APEX::ParametricEQ::SpectralGainTable<true>;
int main(){GainTable lut;lut.prepare();double maxrel=0,maxdb=0; for(int i=0;i<=1000000;i++){double x=-24.+48.*i/1000000.;double a=std::pow(10.,x/20.),b=lut(x); maxrel=std::max(maxrel,std::abs(b/a-1));maxdb=std::max(maxdb,std::abs(20*std::log10(b/a)));} if(maxrel>2e-12||lut(0)!=1.)return 1; std::cout<<std::setprecision(12)<<"max relative error "<<maxrel<<" max dB error "<<maxdb<<"\n"; std::mt19937_64 rng(34);std::uniform_real_distribution<double> d(-24,24);std::vector<double> x(1048576);for(auto& a:x)a=d(rng); for(int j=0;j<5;j++){auto run=[&](auto f){double sum=0;auto st=std::chrono::steady_clock::now();for(int rep=0;rep<8;rep++)for(double a:x)sum+=f(a); auto en=std::chrono::steady_clock::now();return std::pair<double,double>{std::chrono::duration<double,std::milli>(en-st).count(),sum};};auto p=run([](double a){return std::pow(10.,a/20.);});auto q=run([&](double a){return lut(a);});std::cout<<"pow_ms "<<p.first<<" lut_ms "<<q.first<<" ratio "<<p.first/q.first<<" checksum_delta "<<q.second-p.second<<"\n";}}
