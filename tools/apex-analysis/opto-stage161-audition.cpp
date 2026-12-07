#include "stage157-generated.h"
#include "Stage161NoClip.h"
#include "Stage161NoOutputColor.h"
#define main stage144_main
#include "opto-stage144-audition.cpp"
#undef main
int main(int argc,char** argv){
 try{
  require(argc==5,"input output PR Gain");
  auto a=readWav(argv[1]);auto out=fs::path(argv[2]);fs::create_directories(out);
  const double pr=std::stod(argv[3]),gain=std::stod(argv[4]);
  writeWav(out/"full.wav",render<Stage157OptoCandidate>(a,pr,gain));
  writeWav(out/"no-clip.wav",render<Stage161NoClip>(a,pr,gain));
  writeWav(out/"no-output.wav",render<Stage161NoOutputColor>(a,pr,gain));
  // Optical gain reduction and latency must be identical under ablation.
  Stage157OptoCandidate b;Stage161NoClip c;Stage161NoOutputColor d;
  OptoParameters p;p.peakReduction=pr;p.gainDb=gain;b.setParameters(p);c.setParameters(p);d.setParameters(p);
  b.prepare(a.rate);c.prepare(a.rate);d.prepare(a.rate);
  require(b.latencySamples()==c.latencySamples()&&b.latencySamples()==d.latencySamples(),"latency");
  for(int i=0;i<48000;++i){
   float x=float(.4*std::sin(i*.13)),y=x,z=x;
   b.process(&x,nullptr,1);c.process(&y,nullptr,1);d.process(&z,nullptr,1);
   require(b.getGainReductionDb()==c.getGainReductionDb()&&b.getGainReductionDb()==d.getGainReductionDb(),"GR exact");
  }
  return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
