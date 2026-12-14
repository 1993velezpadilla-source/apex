#pragma once
#include <algorithm>
namespace DAW::editorfit
{
inline float scaleFor(int availableW,int availableH,int nativeW,int nativeH)
{
    if(availableW<=0||availableH<=0||nativeW<=0||nativeH<=0)return 1.0f;
    return std::clamp(std::min((float)availableW/nativeW,(float)availableH/nativeH),0.1f,4.0f);
}
}
