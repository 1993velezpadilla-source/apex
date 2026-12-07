#include "opto-quiet-color-stage.h"
#include <array>
#include <iostream>
#include <cstdlib>
using apex::research::QuietColorStage;
struct Measurement { double h2,h3,gain,dc; };
Measurement measure(int fs,int hz,double level) {
    QuietColorStage s; s.prepare(fs);
    const double A=std::pow(10.,level/20.);
    std::array<double,4> re{},im{}; double dc=0;
    for(int i=0;i<2*fs;++i) {
        double t=6.2831853071795864769*hz*i/fs;
        double y=s.process(A*std::sin(t));
        if(i<fs) continue;
        dc+=y/fs;
        for(int h=1;h<=3;++h) {re[h]+=2*y*std::cos(h*t)/fs; im[h]+=2*y*std::sin(h*t)/fs;}
    }
    auto amp=[&](int h){return std::hypot(re[h],im[h]);};
    auto db=[](double x){return 20*std::log10(std::max(x,1e-15));};
    return {db(amp(2)/amp(1)),db(amp(3)/amp(1)),db(amp(1)/A),dc};
}
int main(){
    int checks=0;
    auto check=[&](bool ok){++checks;if(!ok){std::cerr<<"FAIL "<<checks<<'\n';std::exit(1);}};
    for(int fs:{44100,48000,96000}) for(int hz:{100,1000,5000}) {
        auto m=measure(fs,hz,-18);
        check(std::abs(m.dc)<1e-12);check(std::abs(m.gain)<.01);
        check(std::abs(m.h2+50.608)<.02);check(std::abs(m.h3+76.537)<.02);
    }
    auto lo=measure(48000,1000,-30),hi=measure(48000,1000,-18);
    check(std::abs(lo.h2+62.27)<.5);check(std::abs(hi.h2+50.87)<.5);
    check(std::abs(lo.h3+79.96)<6.12);check(std::abs(hi.h3+78.01)<3.824);
    QuietColorStage left,right;left.prepare(48000);right.prepare(48000);
    for(int i=0;i<48000;++i) {check(std::isfinite(left.process(.1)));check(right.process(0)==0);}
    left.reset();check(left.process(0)==0);
    std::cout<<"PASS "<<checks<<" checks\n";
}
