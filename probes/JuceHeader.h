#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <array>
namespace juce {
template<typename T>struct MathConstants{static constexpr T pi=3.1415926535897932384626433832795;static constexpr T halfPi=pi/2; static constexpr T twoPi=2*pi;};
template<typename T> T jmax(T a,T b){return std::max(a,b);}
template<typename T> T jmin(T a,T b){return std::min(a,b);}
template<typename T> T jlimit(T l,T hi,T a){return std::max(l,std::min(a,hi));}
}
#include <cassert>
#include <vector>
#include <cstring>
#include <type_traits>
#include <cstddef>
#define jassert(cond) assert(cond)
namespace juce {
template<typename T>struct AudioBuffer {
  std::vector<T> data;
  std::array<T*,2> p{};
  int channels=0;
  int getNumChannels()const{return channels;}
  void setSample(int c,int i,T value){p[c][i]=value;}
  AudioBuffer(T** ext,int c,int){channels=c;for(int k=0;k<c;++k)p[k]=ext[k];}
  AudioBuffer()=default;
  AudioBuffer(int c,int n){setSize(c,n);}
  void setSize(int c,int n,bool=false,bool=false,bool=false){
    channels=c;data.resize(size_t(c)*n);
    for(int k=0;k<c;k++)p[k]=data.data()+n*k;
  }
  T* getWritePointer(int c){return p[c];}
  const T* getReadPointer(int c)const{return p[c];}
  T getSample(int c,int i)const{return p[c][i];}
  T*const* getArrayOfWritePointers(){return p.data();}
  void copyFrom(int c,int at,const AudioBuffer& s,int k,int pos,int n){std::copy_n(s.p[k]+pos,n,p[c]+at);}
  void copyFrom(int c,int at,const T* src,int n){std::copy_n(src,n,p[c]+at);}
};
}
