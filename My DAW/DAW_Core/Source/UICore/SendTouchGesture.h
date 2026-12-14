#pragma once

namespace DAW {
// One finger owns either an active level or scrolling for its whole gesture.
// A level touch is claimed immediately; elapsed press time is irrelevant.
class SendTouchGesture {
public:
    enum class Release { Ignore, Level, Tap, None };
    bool begin(int finger,int x,int y,bool activeLevel) noexcept
    {
        if(finger_>=0){cancelled_=true;return false;}
        finger_=finger;startX_=x;startY_=y;level_=activeLevel;moved_=cancelled_=false;return true;
    }
    bool move(int finger,int x,int y) noexcept
    {
        if(finger!=finger_||cancelled_)return false;
        markMoved(x,y);return true;
    }
    Release release(int finger,int x,int y) noexcept
    {
        if(finger!=finger_)return Release::Ignore;
        markMoved(x,y);
        const auto result=level_?Release::Level:!cancelled_&&!moved_?Release::Tap:Release::None;
        finger_=-1;return result;
    }
    bool level() const noexcept {return level_;}
    bool moved() const noexcept {return moved_;}
    bool cancelled() const noexcept {return cancelled_;}
    int deltaY(int y) const noexcept {return y-startY_;}
private:
    void markMoved(int x,int y) noexcept
    {
        const long long dx=x-startX_,dy=y-startY_,threshold=level_?3:7;
        moved_|=dx*dx+dy*dy>=threshold*threshold;
    }
    int finger_=-1,startX_=0,startY_=0;
    bool level_=false,moved_=false,cancelled_=false;
};
}
