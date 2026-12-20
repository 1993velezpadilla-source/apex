#include "../../Source/UICore/TouchIntent.h"
#include "../../Source/UICore/KineticScroll.h"
#include <cassert>
#include <cstdio>

int main()
{
    using namespace DAW;
    using P = TouchIntent::Phase;
    int cases = 0;
    for (int id : {0,1,2,8,16})
    for (int sign : {-1,1})
    {
        TouchIntent input;
        assert(input.begin(id));
        assert(input.direction(id,sign*4.f,sign*4.f) == P::pending);
        assert(input.direction(id,sign*7.f,3.f) == P::horizontal);
        assert(input.direction(id,0.f,60.f) == P::horizontal);
        assert(!input.tap(id,0,0));
        assert(input.begin(id));
        assert(input.direction(id,4.f,sign*12.f) == P::vertical);
        assert(input.direction(id,sign*80.f,4.f) == P::vertical);
        input.clear();
        assert(input.begin(id));
        assert(input.direction(id,16.f,sign*15.f) == P::cancelled);
        assert(!input.tap(id,0,0));
        assert(input.begin(id));
        assert(!input.begin(id+1));
        assert(!input.tap(id+1,0,0));
        assert(!input.tap(id,0,0));
        assert(input.begin(id));
        input.travel(id,sign*12.f,0);
        assert(!input.tap(id,0,0));
        assert(input.begin(id));
        assert(input.tap(id,sign*3.f,3.f));
        for (double dt : {4.,8.,12.,16.,24.})
        {
            KineticScroll flick;
            flick.begin(200,0);
            flick.sample(200+20*sign,dt);
            flick.sample(200+40*sign,2*dt);
            flick.sample(200+39*sign,3*dt);
            auto reverse = flick;
            flick.release(3*dt+2);
            assert((flick.advance(200+39*sign,0,400,3*dt+18)-200-39*sign)*sign>0);
            reverse.sample(200+37*sign,4*dt);
            reverse.release(4*dt+2);
            const auto travel = (reverse.advance(200+37*sign,0,400,4*dt+18)-200-37*sign)*sign;
            // At slow release (2px in 24ms) stop instead of launching a fling.
            if (dt > 20.) assert(travel == 0. && !reverse.active());
            else assert(travel < 0.);
            reverse.begin(200,0);
            reverse.sample(200+35*sign,dt);
            reverse.sample(200+22*sign,2*dt);
            reverse.release(2*dt+1);
            assert((reverse.advance(200+22*sign,0,400,2*dt+17)-200-22*sign)*sign<0);
            ++cases;
        }
    }
    std::printf("Touch intent, tap, lift and reversal passed %d cases.\n",cases);
}
