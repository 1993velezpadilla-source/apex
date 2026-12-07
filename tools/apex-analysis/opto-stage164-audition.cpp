#include "stage157-generated.h"
#define main stage144_main
#include "opto-stage144-audition.cpp"
#undef main
int main(int argc,char** argv){
 try{
  require(argc==5,"input output PR Gain");
  auto a=readWav(argv[1]);auto out=fs::path(argv[2]);fs::create_directories(out);
  writeWav(out/"full.wav",render<Stage157OptoCandidate>(a,std::stod(argv[3]),std::stod(argv[4])));
  return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
