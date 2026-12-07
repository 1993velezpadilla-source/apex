// Reuse exactly the Stage 134 experimental residual, not a production change.
#define main stage134_fit_main
#include "opto-stage134-test.cpp"
#undef main
constexpr Coeff calibrated{-1.132808011,0.008643212707,-0.01282043234,0.02213917945,0.13476925,0.003242250062};
struct Probe {
    double residualRms=0,baseRms=0,peak=0,gr=0;
    std::array<C,4> base{},out{},res{};
};
Probe probe(int fs,double level,double gain,const std::array<int,2>& tones,const std::array<int,4>& bins){
    ApexOptoLevelerCore core;OptoParameters p;p.peakReduction=50;p.gainDb=gain;p.colorEnabled=true;
    core.setParameters(p);core.prepare(fs);Residual r;r.prepare(fs,core.latencySamples());
    Probe m;const double A=std::pow(10.,level/20.);int count=0;
    for(int i=0;i<3*fs;++i){
        double phase=2*pi*i/fs;
        float x=float(A*(tones[1]?(std::sin(tones[0]*phase)+std::sin(tones[1]*phase))*.5:std::sin(tones[0]*phase))),y=x;
        core.process(&y,nullptr,1);auto v=r.process(x);double add=0;
        for(int j=0;j<n;++j)add+=calibrated[j]*v[j];
        double z=y+add;check(std::isfinite(z),"finite stress");
        if(i<2*fs)continue;
        ++count;m.peak=std::max(m.peak,std::abs(z));m.residualRms+=add*add;m.baseRms+=double(y)*y;
        for(int k=0;k<4;++k){C rot=std::polar(2./fs,-bins[k]*phase);m.base[k]+=double(y)*rot;m.out[k]+=z*rot;m.res[k]+=add*rot;}
    }
    m.residualRms=std::sqrt(m.residualRms/count);m.baseRms=std::sqrt(m.baseRms/count);m.gr=core.getGainReductionDb();return m;
}
int main(){
    std::cout<<std::setprecision(10);int warnings=0;
    for(int fs:{44100,48000,96000}){
        for(double lev:{-30.,-12.,-6.})for(double gain:{0.,14.5,29.}){
            auto m=probe(fs,lev,gain,{100,0},{100,300,500,700});
            double relative=db(m.residualRms/std::max(m.baseRms,1e-15));
            std::cout<<"LEVEL fs="<<fs<<" input="<<lev<<" gain="<<gain<<" residualRelativeDb="<<relative<<" peak="<<m.peak<<" gr="<<m.gr<<"\n";
            if(relative>-20.)++warnings;
        }
        // 7/8 kHz two-tone IM3: 6 and 9 kHz. These are non-aliased
        // products at every test rate. No Silver targets available.
        auto m=probe(fs,-12,14.5,{7000,8000},{7000,8000,6000,9000});
        double baseFund=std::max(std::abs(m.base[0]),std::abs(m.base[1]));
        double outFund=std::max(std::abs(m.out[0]),std::abs(m.out[1]));
        std::cout<<"IMD fs="<<fs<<" base6k="<<db(std::abs(m.base[2])/baseFund)<<" new6k="<<db(std::abs(m.out[2])/outFund)<<" base9k="<<db(std::abs(m.base[3])/baseFund)<<" new9k="<<db(std::abs(m.out[3])/outFund)<<"\n";
        // At 15 kHz the cubic third harmonic is 45 kHz; it folds into
        // the audio band at 44.1/48 kHz. At 96 kHz it is not aliased.
        const int folded=fs==44100?900:fs==48000?3000:45000;
        auto alias=probe(fs,-12,14.5,{15000,0},{15000,folded,1000,2000});
        double aliasDb=db(std::abs(alias.res[1])/std::max(std::abs(alias.base[0]),1e-15));
        std::cout<<"CUBIC fs="<<fs<<" productHz="<<folded<<" folded="<<(fs!=96000)<<" residualDbc="<<aliasDb<<"\n";
        if(fs!=96000 && aliasDb>-90.)++warnings;
    }
    // The frozen residual is independent of output gain: this is an
    // observed structural risk, not a validated Silver gain law.
    auto low=probe(48000,-12,0,{100,0},{100,300,500,700});
    auto high=probe(48000,-12,29,{100,0},{100,300,500,700});
    check(low.residualRms==high.residualRms,"unscaled residual invariant");
    std::cout<<"GAIN_LAW residualLow="<<low.residualRms<<" residualHigh="<<high.residualRms<<"\n";
    std::cout<<"ENGINEERING_WARNINGS "<<warnings<<" (heuristic flags, no Silver reference)\n";
    std::cout<<"PASS "<<checks<<" finite/structural checks; NOT a production admission\n";
    return 0;
}
