// Build: c++ -std=c++17 -Wall -Wextra -Werror ApexRadialGeometryPortableTests.cpp -o radial && ./radial
#include "../../Source/UICore/ApexRadialGeometry.h"
#include "../../Source/UICore/ApexRadialSelection.h"
#include <cassert>
#include <string>
#include <iostream>

int main()
{
    using DAW::ApexRadialGeometry;
    constexpr int n = 8;
    // Each pointer kind uses identical screen-space geometry.
    assert(ApexRadialGeometry::sectorAt(100, 40, 100, 100, 20, 80, n) == 0);
    assert(ApexRadialGeometry::sectorAt(150, 50, 100, 100, 20, 80, n) == 1);
    assert(ApexRadialGeometry::sectorAt(160, 100, 100, 100, 20, 80, n) == 2);
    assert(ApexRadialGeometry::sectorAt(150, 150, 100, 100, 20, 80, n) == 3);
    assert(ApexRadialGeometry::sectorAt(100, 160, 100, 100, 20, 80, n) == 4);
    assert(ApexRadialGeometry::sectorAt(50, 150, 100, 100, 20, 80, n) == 5);
    assert(ApexRadialGeometry::sectorAt(40, 100, 100, 100, 20, 80, n) == 6);
    assert(ApexRadialGeometry::sectorAt(50, 50, 100, 100, 20, 80, n) == 7);
    assert(ApexRadialGeometry::sectorAt(100, 100, 100, 100, 20, 80, n) == -1);
    assert(ApexRadialGeometry::sectorAt(190, 100, 100, 100, 20, 80, n) == -1);
    assert(ApexRadialGeometry::sectorAt(100, 40, 100, 100, 20, 80, 0) == -1);
    assert(ApexRadialGeometry::isCentre(100, 100, 100, 100, 20));
    assert(!ApexRadialGeometry::isCentre(160, 100, 100, 100, 20));
    for (double radius : { 58.0, 95.0, 105.0, 146.0, 172.0 })
        for (int slots = 1; slots <= 8; ++slots)
            for (int slot = 0; slot < slots; ++slot)
            {
                auto box = ApexRadialGeometry::labelBox(slot, slots, radius, radius >= 105 && slots >= 3);
                assert(box.width > 0 && box.height > 0);
                for (int y = box.y; y <= box.y + box.height; ++y)
                    for (int x = box.x; x <= box.x + box.width; ++x)
                        assert(ApexRadialGeometry::safeSectorAt(x, y, 0, 0, radius * 0.34, radius, slots) == slot);
            }
    using G=DAW::ApexRadialGesture;
    G gesture;
    for(int cycle=0;cycle<128;++cycle)
    {
        gesture.begin(0,3);
        assert(gesture.release(0,3)==3);
        gesture.begin(0,G::centre);
        assert(gesture.release(0,5)==5);
        gesture.begin(0,3);
        assert(gesture.release(0,G::centre)==G::neutral);
        gesture.begin(0,G::centre);
        assert(gesture.release(0,G::centre)==G::centre);
        gesture.begin(0,G::outside);
        assert(gesture.release(0,3)==G::neutral);
        gesture.begin(0,G::outside);
        assert(gesture.release(0,G::outside)==G::outside);
        gesture.begin(0,G::neutral);
        assert(gesture.release(0,3)==G::neutral);
        gesture.begin(0,3);
        gesture.begin(1,4);
        assert(gesture.release(1,4)==G::neutral);
        assert(gesture.release(0,3)==G::neutral);
        gesture.begin(0,3);
        assert(gesture.release(1,3)==G::neutral);
        assert(gesture.release(0,3)==G::neutral);
        gesture.begin(0,3);
        gesture.cancel();
        assert(gesture.release(0,3)==G::neutral);
        assert(!gesture.active());
    }
    // Rebuild the wheel from model state after each release. Test taps,
    // centre flicks and cancelled gestures across mouse, finger and pen.
    using Selection = DAW::ApexRadialSelection;
    enum class Mode { idle, pitch, cut };
    for (int pointer : {0, 1, 2})
    {
        Mode active = Mode::idle;
        auto release = [&](int origin, int end)
        {
            gesture.begin(pointer, origin);
            const int slot = gesture.release(pointer, end);
            if (slot >= 0) active = Selection::toggle(active, slot == 0 ? Mode::pitch : Mode::cut, Mode::idle);
        };
        release(0, 0); assert(active == Mode::pitch);
        release(1, 1); assert(active == Mode::cut);
        release(1, G::centre); assert(active == Mode::cut);
        release(1, 1); assert(active == Mode::idle);
        release(G::centre, 0); assert(active == Mode::pitch);
        release(G::centre, 0); assert(active == Mode::idle);
    }
    struct Lane
    {
        std::string key = "track.volume";
        bool visible = false;
        std::string getActiveAutomationParameterId() const { return key; }
        void setActiveAutomationParameterId(const std::string& s) { key = s; }
        bool isAutomationVisible() const { return visible; }
        void setAutomationVisible(bool v) { visible = v; }
    } lane;
    for (auto* key : {"track.volume", "track.pan", "plugin.mix", "send.level", "clip.pitch"})
    {
        assert(Selection::visibleTarget(lane).empty());
        Selection::toggleTarget(lane, key);
        assert(Selection::visibleTarget(lane) == key);
        Selection::toggleTarget(lane, "track.solo");
        assert(Selection::visibleTarget(lane) == "track.solo");
        Selection::toggleTarget(lane, key);
        Selection::toggleTarget(lane, key);
        assert(Selection::visibleTarget(lane).empty() && lane.key == key);
    }
    // The playlist wheel retains 14 ordered actions even when individual
    // entries are disabled. The same slot maps to the same direction on
    // both pages, and More never becomes a destructive action.
    constexpr int playlistActions=14;
    assert(ApexRadialGeometry::pageCount(playlistActions)==2);
    assert(ApexRadialGeometry::slotCount(playlistActions)==8);
    assert(ApexRadialGeometry::actionAtSlot(7,playlistActions,0)==-2);
    assert(ApexRadialGeometry::actionAtSlot(7,playlistActions,1)==-1);
    constexpr double pi=3.14159265358979323846;
    for(int page=0;page<2;++page)
        for(int slot=0;slot<7;++slot)
        {
            const double angle=-pi/2+(slot+0.5)*2*pi/8;
            const int hit=ApexRadialGeometry::safeSectorAt(100+60*std::cos(angle),
                100+60*std::sin(angle),100,100,20,80,8);
            assert(hit==slot);
            assert(ApexRadialGeometry::actionAtSlot(hit,playlistActions,page)==page*7+slot);
        }
    std::cout << "APEX Flow radial geometry, label containment, gesture ownership and playlist layout passed\n";
}
