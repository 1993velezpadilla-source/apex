#include "../../Source/UICore/QuickSwipeGesture.h"
#include <iostream>
#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; return 1; } } while (false)

int main()
{
    using G = DAW::QuickSwipeGesture;
    const G::Context finger { 2, 1, 22, 91, 73 };
    G g;
    g.begin(false, finger);
    g.drag(finger, 24, 0, true);
    CHECK(!g.finish(finger, 32, 0, true, true));
    for (int kind : {0, 1, 2})
        for (float dx : {-36.f, 36.f})
        {
            const G::Context contact {kind == 2 ? 100 : 0, kind, 84, 1, 2};
            g.begin(true, contact);
            g.drag(contact, dx, 2, true);
            CHECK(g.finish(contact, dx, 2, true, true));
            CHECK(!g.finish(contact, dx, 2, true, true));
        }
    g.begin(true, finger);
    CHECK(!g.finish(finger, 20, 0, true, true)); // no motion evidence
    for (auto changed : {G::Context{3,1,22,91,73}, {2,2,22,91,73}, {2,1,23,91,73},
                         {2,1,22,92,73}, {2,1,22,91,74}})
    {
        g.begin(true, finger);
        g.drag(finger, 20, 2, true);
        CHECK(!g.finish(changed, 50, 0, true, true));
        g.begin(true, finger);
        g.drag(changed, 20, 2, true);
        g.drag(finger, 20, 2, true);
        CHECK(!g.finish(finger, 50, 0, true, true));
    }
    for (int mode = 0; mode < 8; ++mode)
    {
        g.begin(true, finger);
        if (mode == 0) g.drag(finger, 2, 12, true); // navigation first
        if (mode == 1) g.drag(finger, 12, 13, true); // diagonal first
        if (mode == 2) g.drag(finger, 14, 1, false); // left lane or busy
        g.drag(finger, 18, 1, true);
        if (mode == 3) g.cancel(); // escape, view change, focus loss
        CHECK(!g.finish(finger, mode == 4 ? 8 : 20, mode == 5 ? 15 : 0, mode != 6, mode != 7));
    }
    CHECK(G::covers(10, 30, 10, 40));
    CHECK(G::covers(10, 30, 15, 21));
    CHECK(!G::covers(10, 30, 15, 41));
    CHECK(!G::covers(10, 30, 4, 15));
    CHECK(!G::covers(10, 30, 20, 20));
    CHECK(!G::covers(10, INT64_MAX, 15, 20));
    std::cout << "APEX_QUICK_SWIPE_PASS\n";
}
