#define APEX_VOCAL_REST_TEST 1
#include "../../Research/LiveTuneV3/Prototype/PitchDetector.h"
#include <cstdio>
#include <cassert>

#if !defined(APEX_LITE) || !APEX_LITE
#error Compile with -DAPEX_LITE=1
#endif

int main()
{
    using namespace apex::v3;
    static PitchDetector optimized,reference;
    reference.forceReference=true;
    static float signal[8192];
    unsigned seed=110304;
    int count=0,voiced=0;
    for(int rate : {44100,48000,88200,96000})
    {
        for(int j=0;j<48;++j)
        {
            const double fundamental=65.0+13.25*j;
            for(int i=0;i<8192;++i)
            {
                seed=1664525u*seed+1013904223u;
                const double noise=(int(seed>>16)-32768)/32768.;
                const double phase=6.283185307179586*fundamental*i/rate;
                signal[i]=float(.45*std::sin(phase)+.1*std::sin(phase*2.)+.12
                              +noise*(j%11==0?.42:.019));
            }
            for(int n : {2048,1788,4096,8192,4097,3072,4000,1920})
            {
                // Include lags that end exactly at half the transform.
                const int hi=std::min((n-2)/2, std::min(2048,int(rate/40)));
                const double low=j%3==0?(rate/(hi-.25)):std::max(75.,rate/(double(hi)-1.));
                const bool guard=j%4==1;
                const double threshold=.5+.025*(j%21);
                const auto x=optimized.analyze(signal,n,rate,low,1000.,guard,.004,true,threshold);
                const auto y=reference.analyze(signal,n,rate,low,1000.,guard,.004,true,threshold);
                if(x.voiced!=y.voiced || x.hz!=y.hz || x.confidence!=y.confidence)
                {
                    std::fprintf(stderr,"Mismatch at rate=%d frame=%d length=%d, %.17g vs %.17g, %.17g vs %.17g\n",
                                 rate,j,n,x.hz,y.hz,x.confidence,y.confidence);
                    return 1;
                }
                voiced+=int(x.voiced);
                ++count;
            }
        }
    }
    assert(voiced>count/2 && voiced<count);
    std::printf("PASS Live Tune pitch detector: %d frames, %d voiced\n",count,voiced);
}
