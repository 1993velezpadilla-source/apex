// C++17, no window or audio device required.
#include "../../Source/BubblegumKnobCore/TouchParameterMotion.h"
#include <cmath>
#include <cstdio>
#include <limits>

int main()
{
    using Motion = DAW::TouchParameterMotion;
    using Axis = Motion::Axis;
    Motion motion;
    int checks = 0;
    #define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr,"Failed at line %d\n",__LINE__); return 1; } } while (false)
    for (auto axis : {Axis::horizontal, Axis::vertical})
    {
        motion.start(0,0,axis);
        for (int x=-5;x<=5;++x)
            for (int y=-5;y<=5;++y)
            {
                CHECK(motion.move(float(x),float(y))==0.f);
                CHECK(!motion.active());
            }
        CHECK(motion.move(std::numeric_limits<float>::infinity(),0.f)==0.f);
        CHECK(!motion.active());
    }

    for (float direction : {-1.f,1.f})
    {
        motion.start(20,50,Axis::vertical);
        CHECK(motion.move(20+80*direction,50)==0.f);
        CHECK(!motion.active());
        CHECK(motion.move(22,50-25*direction)==20*direction);
        CHECK(motion.active());
        CHECK(motion.move(40,50-25*direction)==0.f);
        CHECK(motion.move(50,50-26*direction)==direction);
        CHECK(motion.move(100,50-26*direction)==0.f);
        CHECK(std::abs(motion.move(100,50-36*direction)-2*direction)<1.e-5f);
        CHECK(motion.move(20,50-36*direction)==0.f);
        CHECK(motion.move(20,50-35*direction)==-direction);

        motion.start(20,50,Axis::horizontal);
        CHECK(!motion.active());
        CHECK(motion.move(20+25*direction,54)==20*direction);
        CHECK(motion.move(20+25*direction,25)==0.f);
        CHECK(motion.move(20+35*direction,49)==10*direction);

        for (int steps : {1,2,4,5,10,20,25,50,100})
        {
            Motion second;
            motion.start(20,50,Axis::vertical);
            second.start(20,50,Axis::horizontal);
            float vertical=0, horizontal=0;
            for (int n=1; n<=steps; ++n)
            {
                const float distance = direction * 100.f * n / steps;
                vertical += motion.move(20,50-distance);
                horizontal += second.move(20-distance,50);
            }
            CHECK(vertical==95.f*direction);
            CHECK(horizontal==-95.f*direction);
        }
    }
    std::printf("Touch parameter motion passed %d checks.\n", checks);
}
