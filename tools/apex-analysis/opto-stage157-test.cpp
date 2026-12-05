#include "stage157-generated.h"
#include "stage143-generated.h"
#include <iostream>
#include <cstdlib>
#include <vector>
using namespace APEX::Compressor;
int checks=0;
void check(bool b,const char* s){++checks;if(!b){std::cerr<<"FAIL "<<s<<"\n";std::exit(1);}}
int main(){
 for(int fs:{8000,44100,48000,96000,192000}){
  for(int hz:{100,1000,3000,8000,16000}){
   if(hz>=fs*.45)continue;
   apex::research::stage157::AirShelf f;f.prepare(fs);double a=0,b=0;
   for(int i=0;i<fs;++i){double x=.1*std::sin(6.283185307179586*hz*i/fs),y=f.process(x);if(i>=fs/2){a+=x*x;b+=y*y;}check(std::isfinite(y),"finite shelf");}
   double db=10*std::log10(b/a);std::cout<<"SHELF "<<fs<<" "<<hz<<" "<<db<<"\n";
   check(db>=-.001&&db<=.501,"bounded response");if(hz==8000)check(std::abs(db-.25)<.001,"half gain at corner");
  }
  for(int mode=0;mode<4;++mode)for(bool zero:{false,true})for(double pr:{0.,25.,50.,100.}){
   OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.colorEnabled=mode!=1;p.mix=mode==2?0.:1.;p.bypass=mode==3;
   Stage143OptoCandidate a;Stage157OptoCandidate b,c;
   a.setParameters(p);b.setParameters(p);c.setParameters(p);
   a.prepare(fs);b.prepare(fs);c.prepare(fs);
   a.setZeroLatencyMode(zero);b.setZeroLatencyMode(zero);c.setZeroLatencyMode(zero);
   check(a.latencySamples()==b.latencySamples(),"latency");
   std::vector<float> x(4096),y(4096),z(4096),r(4096),s(4096),t(4096);
   for(int i=0;i<4096;++i)x[i]=y[i]=z[i]=float(.3*std::sin(i*.17)+.1*std::sin(i*1.9));
   a.process(x.data(),r.data(),4096);b.process(y.data(),s.data(),4096);
   for(int i=0;i<4096;i+=64)c.process(z.data()+i,t.data()+i,64);
   check(a.getGainReductionDb()==b.getGainReductionDb(),"GR exact");
   for(int i=0;i<4096;++i){check(std::isfinite(y[i]),"finite");check(s[i]==0,"silent channel");check(y[i]==z[i],"partition exact");if(mode!=0)check(x[i]==y[i],"inactive exact");}
  }
 }
 std::cout<<"PASS "<<checks<<" checks; research only\n";
}
