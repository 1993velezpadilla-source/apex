#include "opto-stage171-residual.h"
#include <iostream>
#include <iomanip>
#include <cmath>
using apex::research::stage171::Residual;
int main(){std::cout<<std::setprecision(17);for(int hz:{100,3000,7000,11000,15000,19000})for(double amp:{.5,.8,1.4}){Residual r;r.prepare();for(int i=0;i<8192;++i){double x=amp*std::sin(6.2831853071795864769*hz*i/48000.);std::cout<<hz<<","<<amp<<","<<i<<","<<x<<","<<r.process(x)<<"\n";}}}
