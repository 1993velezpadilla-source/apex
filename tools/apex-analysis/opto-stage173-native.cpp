#include "opto-stage171-residual.h"
#include <fstream>
#include <iostream>
#include <chrono>
#include <vector>
#include <algorithm>
using apex::research::stage171::Residual;
int main(int argc,char** argv){
 if(argc!=3)return 1;
 std::ifstream in(argv[1],std::ios::binary);std::ofstream out(argv[2],std::ios::binary);
 Residual l,r;l.prepare();r.prepare();double x[2],y[2];size_t n=0;
 while(in.read(reinterpret_cast<char*>(x),sizeof x)){y[0]=l.process(x[0]);y[1]=r.process(x[1]);out.write(reinterpret_cast<char*>(y),sizeof y);++n;}
 if(!in.eof()||in.gcount()!=0||!out||!n)return 2;
 for(double amp:{.1,.8,1.4}){std::vector<double> v(100000),times;for(size_t i=0;i<v.size();++i)v[i]=amp*std::sin(.13*i);volatile double sink=0;
 for(int k=0;k<5;++k){l.reset();r.reset();auto t=std::chrono::steady_clock::now();for(double z:v)sink+=l.process(z)+r.process(-z);times.push_back(std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-t).count()/v.size());}
 std::sort(times.begin(),times.end());std::cout<<"amp="<<amp<<" stereo_ns="<<times[2]<<" sink="<<sink<<"\n";}
}
