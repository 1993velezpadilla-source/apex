#include "opto-stage175-automation.h"
#include <iostream>
#include <vector>
#include <cstdlib>
using apex::research::stage175::Stereo;
int main(){unsigned long long checks=0;auto check=[&](bool x){++checks;if(!x)std::exit(1);};
 for(double fs:{44100.,48000.,96000.}){Stereo a,b;a.prepare(fs,8);b.prepare(fs,8);std::vector<double> out(32768);double maxstep=0;
 for(int i=0;i<32768;++i){double x=1.4,y=0;double gain=(i/4096)%2?22:8;a.process(x,y,gain);check(std::isfinite(x)&&y==0);out[i]=x;if(i>100)maxstep=std::max(maxstep,std::abs(x-out[i-1]));if(i==4095)check(x==1.4);if(i==8191)check(std::abs(x-.799986)<.002);}
 for(int i=0;i<32768;i+=37)for(int j=i;j<std::min(i+37,32768);++j){double x=1.4,y=0;b.process(x,y,(j/4096)%2?22:8);check(x==out[j]&&y==0);}
 check(maxstep<.004);std::cout<<"fs="<<fs<<" max_automation_step="<<maxstep<<"\n";
 Stereo c;c.prepare(fs,22);for(int i=0;i<8192;++i){double x=1.4,y=-1.4;c.process(x,y,22,false);check(x==-y);if(i==8191)check(std::abs(x-1.4)<1e-6);}
 }std::cout<<"PASS "<<checks<<" checks\n";}
