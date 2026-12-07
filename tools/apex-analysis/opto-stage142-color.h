#pragma once
#include <algorithm>
#include <cmath>
namespace apex::research::stage142 {
struct TransitionColor {
    double peak=0,dc9=0,dc15=0,release=0,alpha=0;
    void prepare(double fs) noexcept {
        peak=dc9=dc15=0;
        release=std::exp(-1/(.020*fs));alpha=std::exp(-6.283185307179586*5/fs);
    }
    static double window(double x,double lo,double centre,double hi) noexcept {
        const double width=x<centre?centre-lo:hi-centre;
        const double u=std::clamp(1-std::abs(x-centre)/width,0.,1.);
        return u*u*(3-2*u);
    }
    double process(double dry) noexcept {
        peak=std::max(std::abs(dry),peak*release);
        const double z9=std::clamp(dry,-.5,.5),z15=std::clamp(dry,-.26,.26);
        const double w9=window(peak,.265,.3548133892335755,.475);
        const double w15=window(peak,.132,.1778279410038923,.24);
        const double e9=w9*z9*z9,e15=w15*z15*z15;
        dc9=alpha*dc9+(1-alpha)*e9;dc15+=(1-alpha)*(e15-dc15);
        const double p=std::min(peak,.26);
        const double odd=w15*z15*(z15*z15-.75*p*p);
        return .4794054121*(e9-dc9)-.1179764856*(e15-dc15)+1.10723852*odd;
    }
};
}
