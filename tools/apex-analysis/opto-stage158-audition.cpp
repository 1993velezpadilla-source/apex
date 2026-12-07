#include "stage157-generated.h"
#define main stage144_main
#include "opto-stage144-audition.cpp"
#undef main
int main(int argc,char** argv){
 try{
  require(argc==5,"input output PR Gain");
  auto a=readWav(argv[1]);auto out=fs::path(argv[2]);fs::create_directories(out);
  const double pr=std::stod(argv[3]),gain=std::stod(argv[4]);
  writeWav(out/"04-stage143.wav",render<Stage143OptoCandidate>(a,pr,gain));
  writeWav(out/"07-stage157.wav",render<Stage157OptoCandidate>(a,pr,gain));
  for(int rate:{44100,48000,96000})for(double p:{0.,25.,50.}){
   double old=bench<Stage143OptoCandidate>(rate,p),now=bench<Stage157OptoCandidate>(rate,p);
   std::cout<<"CPU fs="<<rate<<" PR="<<p<<" old="<<old<<" new="<<now<<" ns/stereo-frame\n";
  }
  return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
