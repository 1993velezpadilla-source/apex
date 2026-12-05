#include "opto-stage169-residual.h"
#include "opto-stage170-residual.h"
#include <chrono>
#include <iostream>
#include <vector>
#include <cstdlib>
#include <algorithm>
#include <iomanip>
using A=apex::research::stage169::Residual;
using B=apex::research::stage170::Residual;
template<class T> double bench(const std::vector<double>& x){T l,r;l.prepare();r.prepare();volatile double sink=0;auto start=std::chrono::steady_clock::now();for(double z:x)sink+=l.process(z)+r.process(-z);auto ns=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/x.size();if(!std::isfinite(sink))std::exit(1);return ns;}
int main(){unsigned long long checks=0;for(double amp:{.1,.5,.8,1.4})for(double hz:{.01,.13,.71,2.4}){A a;B b;a.prepare();b.prepare();for(int i=0;i<32768;++i){double x=amp*std::sin(hz*i),blend=(i%4096)/4095.;double y=a.process(x,blend),z=b.process(x,blend);if(y!=z||!std::isfinite(z))return 1;++checks;}}
std::vector<double> x(100000);for(double amp:{.1,.8,1.4}){for(size_t i=0;i<x.size();++i)x[i]=amp*std::sin(.13*i);std::vector<double>a,b;for(int k=0;k<5;++k){a.push_back(bench<A>(x));b.push_back(bench<B>(x));}std::sort(a.begin(),a.end());std::sort(b.begin(),b.end());std::cout<<std::setprecision(10)<<"amp="<<amp<<" old_ns="<<a[2]<<" new_ns="<<b[2]<<" speedup="<<a[2]/b[2]<<"\n";}std::cout<<"PASS "<<checks<<" exact comparisons\n";}
