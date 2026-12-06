#include "stage184-generated.h"
#include "stage189-generated.h"
#include "opto-stage176-wrapper.h"
#include "opto-stage192-wrapper.h"
#define main stage144_main
#include "opto-stage144-audition.cpp"
#undef main
int main(int argc,char** argv){try{
 require(argc==5,"input output PR Gain");
 auto a=readWav(argv[1]);auto out=fs::path(argv[2]);fs::create_directories(out);
 double pr=std::stod(argv[3]),gain=std::stod(argv[4]);
 writeWav(out/"stage157.wav",render<Stage157OptoCandidate>(a,pr,gain));
 writeWav(out/"stage180.wav",render<apex::research::stage176::Candidate>(a,pr,gain));
 writeWav(out/"stage184.wav",render<Stage184OptoCandidate>(a,pr,gain));
 writeWav(out/"stage189.wav",render<Stage189OptoCandidate>(a,pr,gain));
 writeWav(out/"stage192.wav",render<apex::research::stage192::Candidate>(a,pr,gain));
 return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
