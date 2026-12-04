#pragma once
#include <cstdint>
#include <algorithm>

namespace DAW {
// Validated source window. Never adds count to a potentially huge source offset.
struct AudioReadWindowCore final
{
    struct Window { bool valid=false; int readable=0; };
    static constexpr Window plan(std::int64_t length,std::int64_t start,
                                 int count,int capacity) noexcept
    {
        if(length<=0||start<0||count<=0||capacity<=0||count>capacity)
            return {};
        if(start>=length)return {true,0};
        return {true,static_cast<int>(std::min<std::int64_t>(length-start,count))};
    }
};
}
