#include "../../My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h"
#include <iostream>
#include <vector>
#include <cmath>
#include <iomanip>
int main(){
 constexpr int sr=48000; constexpr double pi=3.14159265358979323846;
 for(int hold:{1,10}){
 int n=(2+hold+15)*sr, release=(2+hold)*sr;
 APEX::Compressor::ApexOptoLevelerCore c;c.setZeroLatencyMode(true);c.prepare(sr);
 APEX::Compressor::OptoParameters p;p.peakReduction=25;p.gainDb=14.5;c.setParameters(p);
 std::vector<float> l(n),r(n),dry(n);
 for(int i=0;i<n;i++){double a=std::pow(10.,(i>=2*sr&&i<release?-6.:-36.)/20.);dry[i]=l[i]=r[i]=float(a*std::sin(2*pi*1000*i/sr));}
 for(int i=0;i<n;i+=512)c.process(l.data()+i,r.data()+i,std::min(512,n-i));
 auto gain=[&](int start,int count){double a=0,b=0;for(int i=start;i<start+count;i++){a+=double(dry[i])*dry[i];b+=double(l[i])*l[i];}return 10*std::log10(b/a);};
 double high=gain(release-sr/4,sr/4),end=gain(n-sr,sr);
 std::cout<<std::setprecision(10)<<"hold="<<hold<<" high="<<high<<" recovered="<<end<<"\n";
 for(double f:{0.5,0.6321205588285577,0.9}){
 double target=high+f*(end-high);int crossing=-1;
 for(int i=release;i+480<=n;i+=48)if(gain(i,480)>=target){crossing=i-release;break;}
 if(crossing<0)return 1;
 std::cout<<"fraction="<<f<<" elapsed_ms="<<1000.*crossing/sr<<"\n";
 }
 }
}
