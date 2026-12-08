#pragma once

namespace DAW::SoundEngine
{
// One take, one hardware callback. Claims are monotonic, non-overlapping,
// and made BEFORE enqueueing. Failed writes must stop the take rather than
// re-offer audio or silence. Offsets are in hardware samples, not loop time.
class PlaylistRecordCoverage final
{
public:
    struct Claim { bool accepted=false; int gap=0; };
    void begin(int count) noexcept { total_=count>0?count:0; covered_=0; }
    Claim claim(int offset,int count) noexcept
    {
        if(offset<covered_ || offset>total_ || count<=0 || count>total_-offset)
            return {};
        const int gap=offset-covered_;
        covered_=offset+count;
        return {true,gap};
    }
    int remaining() const noexcept{return total_-covered_;}
    int covered() const noexcept{return covered_;}
    int finish() noexcept
    {
        const int tail=remaining();
        total_=covered_=0;
        return tail;
    }
private:
    int total_=0,covered_=0;
};
}
