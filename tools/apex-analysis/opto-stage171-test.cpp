#include "opto-stage171-residual.h"
#include <iostream>
#include <cmath>
#include <cstdlib>
using apex::research::stage171::Residual;
int main(){unsigned long long checks=0;for(double x:{-2.,-1.4,-.8,-.5,0.,.5,.8,1.4,2.}){Residual a,b;a.prepare();b.prepare();double sum=0;for(int i=0;i<8192;++i){double y=a.process(x);if(!std::isfinite(y)||y!=-b.process(-x))return 1;++checks;if(i>=4096)sum+=y;}double expected=std::abs(x)<=.65?x:(x<0?-1.:1.)*(.65+.15*std::tanh((std::abs(x)-.65)/.15));double measured=sum/4096;std::cout<<"input="<<x<<" expected="<<expected<<" measured="<<measured<<"\n";if(std::abs(measured-expected)>.002)return 2;if(std::abs(x)>.65&&std::abs(measured)>=std::abs(x))return 3;++checks;}std::cout<<"PASS "<<checks<<" checks\n";}
