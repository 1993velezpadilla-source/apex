#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#define jassert(x) assert(x)
#define jassertfalse assert(false)
namespace juce {
template<class T> T jmin(T a,T b){return std::min(a,b);}
template<class T> T jmax(T a,T b){return std::max(a,b);}
template<class T> T jlimit(T a,T b,T c){return std::clamp(c,a,b);}
template<class T> struct MathConstants { static constexpr T pi=T(3.14159265358979323846264338327950288),halfPi=pi/2,twoPi=pi*2; };
template<class T> struct AudioBuffer {
    T* getWritePointer(int);
    const T* getReadPointer(int) const;
    void setSize(int,int,bool,bool,bool);
    T getSample(int,int)const;
    void copyFrom(int,int,const AudioBuffer&,int,int,int);
};
}
