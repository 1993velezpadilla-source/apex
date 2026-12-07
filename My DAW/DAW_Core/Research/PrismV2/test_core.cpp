#include "Core.h"
#include <iostream>
#include <complex>
int main(){
 int failures=0;
 for(double sr:{44100.,48000.}) for(double gain:{-15.,15.}){
  prismv2::Bell b; b.prepare(sr,1000,1,gain);
  for(double f:{100.,1000.,10000.}){
   std::complex<double> h{};
   b.prepare(sr,1000,1,gain);
   for(int i=0;i<65536;++i){
    double y=b.process(i==0?1.f:0.f,0);
    if(!std::isfinite(y)||b.process(0,1)!=0) return 1;
    h+=y*std::polar(1.,-6.283185307179586*f*i/sr);
   }
   double db=20*std::log10(std::abs(h));
   std::cout<<sr<<" "<<gain<<" "<<f<<" "<<db<<"\n";
   if(f==1000 && std::abs(db-gain)>0.01) return 2;
   if(sr==48000 && gain==15 && f!=1000){
     double target=f==100?0.456:0.431;
     if(std::abs(db-target)>0.1) { ++failures; std::cout << "REFERENCE_MISMATCH " << f << " error=" << std::abs(db-target) << "\n"; }
   }
  }
 }
 if(failures) { std::cout<<"FAIL reference anchors: "<<failures<<"\n"; return 3; }
 std::cout<<"PASS Bell anchors and stereo isolation\n";
}
