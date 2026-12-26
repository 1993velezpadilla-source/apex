#include "../../Source/UICore/MobilePanelGeometry.h"
#include "../../Source/UICore/ApexRadialGeometry.h"
#include <initializer_list>
#include <limits>
using DAW::mobile::fitBubblegumSends;
using DAW::mobile::phoneCloseTouchBounds;
constexpr bool inside(DAW::mobile::PanelBounds p, int w, int h)
{
    return p.x >= 0 && p.y >= 0 && p.width >= 0 && p.height >= 0
        && static_cast<long long>(p.x) + p.width <= w
        && static_cast<long long>(p.y) + p.height <= h;
}
constexpr bool launcherFeedbackRegression()
{
    using DAW::mobile::launcherReleaseStrength;
    if (launcherReleaseStrength(0) != 1.f || launcherReleaseStrength(40) != 1.f
        || launcherReleaseStrength(110) != .5f || launcherReleaseStrength(180) != 0.f
        || launcherReleaseStrength(std::numeric_limits<std::uint32_t>::max()) != 0.f) return false;
    for (std::uint32_t ms = 41; ms <= 180; ++ms)
        if (launcherReleaseStrength(ms) >= launcherReleaseStrength(ms - 1)) return false;
    return true;
}
static_assert(launcherFeedbackRegression());
constexpr bool faderDoubleTapRegression()
{
    DAW::mobile::FaderTapPair a, b;
    if (a.release(100,10,10,true) || b.release(175,10,10,true)) return false;
    if (!a.release(310,18,15,true) || a.release(380,18,15,true)) return false;
    if (a.release(410,18,15,false) || a.release(540,18,15,true)) return false;
    if (a.release(1000,18,15,true) || a.release(1100,50,15,true)) return false;
    a.clear();
    return !a.release(1200,50,15,true) && a.release(1450,51,15,true);
}
static_assert(faderDoubleTapRegression());
constexpr bool quickMixHeaderFits()
{
    using namespace DAW::mobile;
    for (int width = 0; width <= 800; ++width)
        for (bool editing : {false, true})
        {
            const auto bar = quickMixHeader(width, 44, editing);
            if (!inside(bar.title, width, 44) || !inside(bar.position, width, 44)
                || !inside(bar.add, width, 44)) return false;
            if (bar.title.x + bar.title.width > bar.position.x
                || bar.position.x + bar.position.width > bar.add.x
                || bar.add.x + bar.add.width != width) return false;
            if (width >= 44 && (bar.add.width != 44 || bar.add.height != 44)) return false;
            if (width >= 88 && (bar.position.width < 44 || bar.position.height != 44)) return false;
            if (width >= 160 && bar.title.width < 44) return false;
        }
    return true;
}
static_assert(quickMixHeaderFits());
constexpr bool quickMixControlsFit()
{
    using namespace DAW::mobile;
    for (int width = 160; width <= 800; ++width)
    {
        const int header = quickMixTrackWidth(width);
        if (header != width) return false;
        const auto r = quickMixRow(width);
        for (auto b : {r.name, r.value, r.clip, r.mute, r.solo, r.pan, r.menu, r.fader, r.meter})
            if (!inside(b, width, QuickMixRow::height) || b.width <= 0 || b.height <= 0)
                return false;
        if (r.name.x + r.name.width > r.value.x || r.value.x + r.value.width > r.clip.x
            || r.mute.y + r.mute.height > r.menu.y || r.solo.y + r.solo.height > r.menu.y
            || r.menu.x + r.menu.width > r.pan.x || r.pan.x + r.pan.width > r.fader.x
            || r.meter.y + r.meter.height > r.fader.y)
            return false;
    }
    return true;
}
static_assert(quickMixControlsFit());
static_assert(DAW::mobile::quickMixTrackWidth(0) == 0);

#include "../../Builds/VisualStudio2026/ArrangementEditor/ClipGlueRenderPlan.h"

static bool glueRenderRegression()
{
    using namespace ArrangementEditor::GlueRender;
    for (int origin : {0, 1, 44100, 192000})
        for (int gap : {0, 1, 17, 441, 2048})
            for (int block : {1, 7, 64, 257})
                for (int channel : {0, 1})
                {
                    // Reverse selection order deliberately; four regions with
                    // unequal lengths and three independently preserved gaps.
                    const std::vector<Region> regions{
                        {origin + 46 + 3 * gap, 13, 2, false},
                        {origin + 11 + gap, 19, 2, false},
                        {origin, 11, 2, false},
                        {origin + 30 + 2 * gap, 16, 2, false}};
                    const auto p = makePlan(regions, 100000);
                    if (!p.valid() || p.start != origin || p.length != 59 + 3 * gap
                        || p.slices.size() != regions.size()) return false;
                    auto value = [&](std::size_t i, std::int64_t sample)
                    {
                        return float((i + 1) * 100 + sample + 1) * (channel ? -1.0f : 1.0f);
                    };
                    for (std::int64_t pos = 0; pos < p.length; pos += block)
                    {
                        const auto n = std::min<std::int64_t>(block, p.length - pos);
                        std::vector<float> out(static_cast<std::size_t>(n), 9999.0f);
                        if (!renderBlock(p, pos, out.data(), n,
                            [&](std::size_t i, std::int64_t off, float* dest, std::int64_t count)
                            {
                                if (i >= regions.size() || off < 0 || count > regions[i].length - off)
                                    return false;
                                for (std::int64_t j = 0; j < count; ++j) dest[j] = value(i, off + j);
                                return true;
                            })) return false;
                        for (std::int64_t j = 0; j < n; ++j)
                        {
                            float expected = 0.0f;
                            for (std::size_t i = 0; i < regions.size(); ++i)
                            {
                                const auto local = origin + pos + j - regions[i].start;
                                if (local >= 0 && local < regions[i].length) expected = value(i, local);
                            }
                            if (out[static_cast<std::size_t>(j)] != expected) return false;
                        }
                    }
                }
    if (makePlan({}, 100).error != Error::tooFew
        || makePlan({{0, 3, 0, false}, {5, 3, 1, false}}, 100).error != Error::differentTrack
        || makePlan({{0, 3, 0, false}, {5, 3, 0, true}}, 100).error != Error::locked
        || makePlan({{0, 3, 0, false}, {2, 3, 0, false}}, 100).error != Error::overlap
        || makePlan({{0, 3, 0, false}, {5, 3, 0, false}}, 7).error != Error::tooLong
        || makePlan({{-1, 3, 0, false}, {5, 3, 0, false}}, 100).error != Error::invalidRange
        || makePlan({{0, 3, 0, false}, {std::numeric_limits<std::int64_t>::max(), 1, 0, false}}, 100).error != Error::invalidRange)
        return false;
    const auto p = makePlan({{0, 3, 0, false}, {5, 3, 0, false}}, 100);
    float out[8]{};
    auto missing = [](std::size_t, std::int64_t, float*, std::int64_t) { return false; };
    return !renderBlock(p, 0, out, 8, missing)
        && !renderBlock(p, -1, out, 1, missing)
        && !renderBlock(p, 7, out, 2, missing)
        && renderBlock(p, 3, out, 2, missing)
        && out[0] == 0.0f && out[1] == 0.0f;
}


#include "../../Source/SoundEngineCore/ApexClipGainFadeCore.h"

static bool glueGainFadeRegression()
{
    using Core = DAW::SoundEngine::ApexClipGainFadeCore;
    for (int i=-1000;i<=1000;++i)
    {
        const float pan=float(i)/1000.f;
        float left=0.f,right=0.f;
        Core::panGains(pan,false,left,right);
        const float angle=(pan+1.f)*0.25f*3.14159265358979323846f;
        if(left!=std::cos(angle)||right!=std::sin(angle))return false;
        Core::panGains(pan,true,left,right);
        if(left!=(pan>0.f?1.f-pan:1.f)||right!=(pan<0.f?1.f+pan:1.f))return false;
    }
    if(Core::initialGain(1.f,true)!=1.f||Core::initialGain(1.f,false)!=0.f)return false;
    float bakedGain=Core::initialGain(1.f,true);
    float bakedRamp[128]{};
    Core::gainRamp(bakedGain,1.f,48000.,bakedRamp,128);
    for(float v:bakedRamp)if(v!=1.f)return false;
    // Independent reference of the previous live engine implementation.
    auto oldCurve = [](float x, int curve)
    {
        x = std::max(0.f, std::min(1.f, x));
        switch (std::max(0, std::min(3, curve)))
        {
            case 1: return x*x;
            case 2: return 1.f-(1.f-x)*(1.f-x);
            case 3: return x*x*(3.f-2.f*x);
            default: return x;
        }
    };
    for (int length : {1, 17, 128, 513})
        for (int in : {0, 1, 16, 128, 513})
            for (int out : {0, 1, 16, 128, 513})
                for (int ic = 0; ic < 4; ++ic)
                    for (int oc = 0; oc < 4; ++oc)
                        for (int pos = 0; pos < length; ++pos)
                        {
                            float expected = 1.f;
                            if (in > 0 && pos < in) expected *= oldCurve(float(pos)/float(std::max(1,in)),ic);
                            const int start = std::max(0,length-out);
                            if (out > 0 && pos >= start)
                                expected *= oldCurve(std::max(0.f,std::min(1.f,1.f-float(pos-start)/float(std::max(1,out)))),oc);
                            if (Core::fade(pos,length,in,out,ic,oc) != expected) return false;
                        }
    for (double rate : {44100.,48000.,96000.})
        for (float initial : {0.f,0.25f,1.f,2.f})
            for (float target : {0.f,0.25f,1.f,2.f})
                for (int block : {1,7,64,512})
                {
                    constexpr int total = 8193;
                    std::vector<float> full(total), chunked(total);
                    float wholeLast=initial, blockLast=initial;
                    Core::gainRamp(wholeLast,target,rate,full.data(),total);
                    for (int offset=0; offset<total; offset+=block)
                        Core::gainRamp(blockLast,target,rate,chunked.data()+offset,std::min(block,total-offset));
                    if (full != chunked || wholeLast != blockLast) return false;
                    float reference=initial;
                    const auto coeff=float(1.0-std::exp(-1.0/std::max(1.0,rate*0.010)));
                    for (int s=0;s<total;++s)
                    {
                        if (std::abs(reference-target)>0.0001f)
                        {
                            reference+=(target-reference)*coeff;
                            if (std::abs(reference-target)<0.0001f) reference=target;
                        }
                        else reference=target;
                        if (full[static_cast<std::size_t>(s)]!=reference) return false;
                    }
                }
    return true;
}


#include "../../Builds/VisualStudio2026/ArrangementEditor/ClipGroupMoveCore.h"

static bool groupMoveBoundaryRegression()
{
    using Move = ArrangementEditor::ClipGroupMoveCore;
    for (int64_t earliest : {0,1,17,999,48000})
        for (int64_t gap : {1,19,127,48000,1234567})
            for (int64_t requested : {-2000000,-48001,-17,0,19,48001,2000000})
                for (int first : {1,2,3})
                    for (int span : {0,1,2,3})
                        for (int trackRequest : {-10,-3,-1,0,1,3,10})
                        {
                            const int64_t last = earliest+gap;
                            const auto delta = Move::clamp(requested,trackRequest,earliest,last,
                                first,first+span,1,8);
                            if (delta.samples != std::max(requested,-earliest)
                                || earliest+delta.samples < 0
                                || (last+delta.samples)-(earliest+delta.samples) != gap
                                || first+delta.tracks < 1
                                || first+span+delta.tracks > 8
                                || delta.tracks != std::clamp(trackRequest,1-first,8-first-span))
                                return false;
                            // Undo returns every original integer sample/track.
                            if ((earliest+delta.samples)-delta.samples != earliest
                                || (last+delta.samples)-delta.samples != last
                                || (first+delta.tracks)-delta.tracks != first) return false;
                        }
    const auto nearEnd = Move::clamp(100,0,0,std::numeric_limits<int64_t>::max()-5,1,1,1,8);
    if (nearEnd.samples != 5) return false;
    const auto invalid = Move::clamp(100,2,0,50,0,3,1,8);
    return invalid.samples == 0 && invalid.tracks == 0;
}

int main()
{
    using Pinch = DAW::mobile::PortraitMixerPinch;
    Pinch pinch;
    pinch.begin(80.f, 18.f);
    const auto width = pinch.move(64.f, 20.f);
    const auto stillWidth = pinch.move(80.f, 65.f);
    if (width.axis != Pinch::Axis::width || std::abs(width.ratio - 0.8f) > 0.001f
        || stillWidth.axis != Pinch::Axis::width || stillWidth.ratio != 1.25f) return 93;
    pinch.begin(20.f, 80.f);
    const auto height = pinch.move(20.f, 100.f);
    const auto stillHeight = pinch.move(60.f, 75.f);
    if (height.axis != Pinch::Axis::height || height.ratio != 1.25f
        || stillHeight.axis != Pinch::Axis::height || stillHeight.ratio != 0.75f) return 94;
    for (const auto size : {64, 80, 96, 160, 360})
    {
        const auto standard = DAW::mobile::quickMixRow(360);
        const auto row = DAW::mobile::quickMixRow(360, size);
        if (!inside(row.panLabel, 360, size) || !inside(row.fader, 360, size)
            || row.fader.width != standard.fader.width || row.fader.x != standard.fader.x
            || row.meter.y + row.meter.height > row.fader.y) return 95;
    }
    // Radial wheel uses elapsed time, not frame count. Irregular timer
    // delivery must still reach the same final opacity without overshoot.
    using Radial = DAW::ApexRadialGeometry;
    for (int duration : {85,90,120})
        for (int frameStep : {1,8,16,33,67,250})
        {
            double previousOpen=0.35, previousClose=1.0;
            for (int elapsed=0;elapsed<=duration+frameStep;elapsed+=frameStep)
            {
                const double t=double(elapsed)/duration;
                const auto open=Radial::opacityAt(0.35,1.0,t);
                const auto close=Radial::opacityAt(1.0,0.0,t);
                if (open<previousOpen || open>1.0 || close>previousClose || close<0.0) return 92;
                previousOpen=open; previousClose=close;
            }
            if (previousOpen!=1.0 || previousClose!=0.0) return 92;
        }
    for (int count=0;count<=128;++count)
        if (Radial::pageCount(count)!=(count==0?1:(count+6)/7)) return 92;
    for (int count=0;count<=128;++count)
    {
        const int slots=Radial::slotCount(count);
        if (count>7 && slots!=8) return 92;
        int seen=0;
        for(int page=0;page<Radial::pageCount(count);++page)
            for(int slot=0;slot<slots;++slot)
            {
                const int item=Radial::actionAtSlot(slot,count,page);
                if (item==-2 && (slot!=7 || page+1>=Radial::pageCount(count))) return 92;
                if (item>=0 && item!=seen++) return 92;
                if (item<0 && slot<7 && page*7+slot<count) return 92;
            }
        if (seen!=count) return 92;
    }
    constexpr double pi=3.14159265358979323846;
    for(int slots=2;slots<=8;++slots)
        for(int slot=0;slot<slots;++slot)
        {
            const double boundary=-pi/2+slot*2*pi/slots;
            const double mid=boundary+pi/slots;
            if (Radial::safeSectorAt(70*std::cos(boundary),70*std::sin(boundary),0,0,34,100,slots)!=-1
                || Radial::safeSectorAt(70*std::cos(mid),70*std::sin(mid),0,0,34,100,slots)!=slot
                || Radial::safeSectorAt(35*std::cos(mid),35*std::sin(mid),0,0,34,100,slots)!=-1) return 92;
        }

    if (Radial::pageCount(7)!=1 || Radial::pageCount(8)!=2
        || Radial::opacityAt(0.82,1.0,0.0)!=0.82
        || Radial::opacityAt(0.82,1.0,1.0)!=1.0) return 92;
    // All combinations of tab, pin, action policy and command suppression.
    for (bool editing : {false,true})
        for (bool pinned : {false,true})
            for (bool keepOpen : {false,true})
                for (bool executed : {false,true})
                {
                    const bool expected = editing && !pinned && !keepOpen && executed;
                    if (DAW::mobile::smartToolsAutoClose(editing,pinned,keepOpen,executed)!=expected
                        || DAW::mobile::smartToolsInterceptOutside(pinned)==pinned) return 93;
                }
    // Every visible tool receives an independent floating hint ABOVE its
    // original bounds. Test all columns and rows, including narrow phones.
    for (int w : {160, 240, 280, 320, 354, 390, 852})
        for (int h : {320, 390, 568, 844})
            for (int columns : {2, 3, 4})
                for (int col=0; col<columns; ++col)
                    for (int row=0; row<5; ++row)
                    {
                        const int cellW=(w-16)/columns;
                        const DAW::mobile::PanelBounds tool{8+col*cellW,100+row*60,cellW,60};
                        const auto fit=DAW::mobile::phoneFloatingToolHint(w,h,tool);
                        if (!inside(fit.bounds,w,h)) return 94;
                        if (tool.y+tool.height>h || tool.x+tool.width/2<28
                            || tool.x+tool.width/2>w-28)
                        {
                            if (fit.bounds.height!=0) return 94;
                            continue;
                        }
                        if (fit.bounds.height!=76 || fit.bounds.y+fit.bounds.height!=tool.y
                            || fit.bounds.x+fit.tipX!=tool.x+tool.width/2
                            || fit.bounds.width>300 || fit.tipX<24
                            || fit.tipX>fit.bounds.width-24) return 94;
                        // Geometry is deterministic; repeated show/hide
                        // cannot mutate any of the original tile coordinates.
                        const auto repeat=DAW::mobile::phoneFloatingToolHint(w,h,tool);
                        if (repeat.bounds.x!=fit.bounds.x || repeat.bounds.y!=fit.bounds.y
                            || repeat.tipX!=fit.tipX) return 94;
                    }
    if (DAW::mobile::phoneFloatingToolHint(390,844,{120,20,80,60}).bounds.height!=0
        || DAW::mobile::phoneFloatingToolHint(0,0,{}).bounds.height!=0
        || DAW::mobile::phoneFloatingToolHint(390,844,{-1,120,80,60}).bounds.height!=0)
        return 94;
    // Top strips need space below the button. Clamp the pointer at the
    // left/right edge without hiding either end of the toolbar.
    for (int w : {320, 568, 844, 1024, 1366})
        for (int x : {0, w / 2, w - 36})
            for (int y : {0, 42, 90, 264})
            {
                const auto fit = DAW::mobile::phoneFloatingToolHint(w, 320, {x,y,36,40}, true);
                if (!inside(fit.bounds,w,320) || fit.bounds.height != 76
                    || fit.tipX < 24 || fit.tipX > fit.bounds.width - 24
                    || fit.below != (y < 80)
                    || (fit.below ? fit.bounds.y != y+40 : fit.bounds.y+76 != y)) return 94;
            }
    if (DAW::mobile::phoneFloatingToolHint(390,96,{2,4,40,40},true).bounds.height != 0) return 94;
    if (!groupMoveBoundaryRegression()) return 97;
    if (!glueGainFadeRegression()) return 96;
    if (!glueRenderRegression()) return 95;
    // Sends placement: adversarial anchor/inset sweep across portrait,
    // landscape and collapsed split-screen. A nonempty panel must remain
    // entirely between the APEX header and persistent phone Transport.
    for (int width : { 0, 1, 44, 180, 393, 852 })
        for (int height : { 0, 1, 44, 180, 393, 852 })
            for (int top : { -1, 0, 64, 1000 })
                for (int bottom : { -1, 0, 88, 1000 })
                for (int anchor : { -1000000, 0, 1000000 })
                {
                    const auto phone = fitBubblegumSends(
                        width, height, anchor, anchor, true, top, bottom);
                    if (!inside(phone, width, height))
                        return 902;
                    const int safeTop = top < 0 ? 0 : top > height ? height : top;
                    const int remaining = height - safeTop;
                    const int safeBottom = bottom < 0 ? 0
                        : bottom > remaining ? remaining : bottom;
                    if (phone.height > 0
                        && (phone.y < safeTop
                            || static_cast<long long>(phone.y) + phone.height
                               > static_cast<long long>(height) - safeBottom))
                        return 903;
                    const auto desktop = fitBubblegumSends(
                        width, height, anchor, anchor, false, top, bottom);
                    const auto baseline = fitBubblegumSends(
                        width, height, anchor, anchor, false);
                    if (desktop.x != baseline.x || desktop.y != baseline.y
                        || desktop.width != baseline.width
                        || desktop.height != baseline.height)
                        return 904;
                }
    // Repeated portrait-landscape-portrait transitions must be idempotent:
    // stale popup anchors cannot make Sends drift after a second rotation.
    // This guards against stateful placement assumptions in the geometry API.
    for (int anchorX : { -1000000, 0, 196, 850, 1000000 })
        for (int anchorY : { -1000000, 0, 390, 850, 1000000 })
        {
            const auto portraitBefore = fitBubblegumSends(
                393, 852, anchorX, anchorY, true, 64, 88);
            const auto landscape = fitBubblegumSends(
                852, 393, anchorX, anchorY, true, 64, 88);
            const auto portraitAfter = fitBubblegumSends(
                393, 852, anchorX, anchorY, true, 64, 88);
            if (!inside(landscape, 852, 393)
                || portraitBefore.x != portraitAfter.x
                || portraitBefore.y != portraitAfter.y
                || portraitBefore.width != portraitAfter.width
                || portraitBefore.height != portraitAfter.height)
                return 907;
        }
    // Clip FX Properties: rotation and extreme reserved chrome must never
    // leave a positive-sized panel outside its computed safe rectangle.
    for (int width : { 1, 44, 180, 393, 852 })
        for (int height : { 1, 44, 180, 393, 852 })
            for (int top : { -10, 0, 64, 1000 })
                for (int bottom : { -10, 0, 88, 1000 })
                {
                    const auto fit = DAW::mobile::fitPhoneClipProperties(
                        width, height, top, bottom);
                    if (!inside(fit.safe, width, height)
                        || !inside(fit.window, width, height))
                        return 905;
                    if (fit.window.width > 0 && fit.window.height > 0
                        && !DAW::mobile::phoneClipPropertiesFits(fit, fit.window))
                        return 906;
                }
    // Phone rotation and split-screen: floating Mixer must stay within the
    // header/Transport-safe region, including compact portrait dimensions.
    for (const auto viewport : { DAW::mobile::PanelBounds{ 0, 0, 390, 844 },
                                 { 0, 0, 844, 390 },
                                 { 0, 0, 320, 568 },
                                 { 0, 0, 240, 320 },
                                 { 0, 0, 120, 180 } })
    {
        constexpr int top = 56, bottom = 80;
        const auto fit = DAW::mobile::fitFloatingMixer(
            viewport.width, viewport.height, top, bottom);
        if (!inside(fit.safe, viewport.width, viewport.height)
            || !inside(fit.window, viewport.width, viewport.height)
            || fit.window.width < fit.minimumWidth
            || fit.window.height < fit.minimumHeight
            || fit.window.x < fit.safe.x || fit.window.y < fit.safe.y
            || static_cast<long long>(fit.window.x) + fit.window.width
               > static_cast<long long>(fit.safe.x) + fit.safe.width
            || static_cast<long long>(fit.window.y) + fit.window.height
               > static_cast<long long>(fit.safe.y) + fit.safe.height
            || fit.window.y < top
            || static_cast<long long>(fit.window.y) + fit.window.height
               > viewport.height - bottom)
            return 901;
    }
    // Adversarial orientation/split-screen sweep: the floating Mixer must
    // respect changing header and Transport insets, not only fixed presets.
    for (int width : { 120, 180, 240, 320, 390, 568, 844 })
        for (int height : { 180, 240, 320, 390, 568, 844 })
            for (int top : { 0, 32, 56 })
                for (int bottom : { 0, 48, 80 })
                {
                    if (top + bottom >= height)
                        continue;
                    const auto fit = DAW::mobile::fitFloatingMixer(
                        width, height, top, bottom);
                    if (!inside(fit.safe, width, height)
                        || !inside(fit.window, width, height)
                        || fit.window.x < fit.safe.x
                        || fit.window.y < fit.safe.y
                        || static_cast<long long>(fit.window.x) + fit.window.width
                           > static_cast<long long>(fit.safe.x) + fit.safe.width
                        || static_cast<long long>(fit.window.y) + fit.window.height
                           > static_cast<long long>(fit.safe.y) + fit.safe.height
                        || fit.window.y < top
                        || static_cast<long long>(fit.window.y) + fit.window.height
                           > height - bottom)
                        return 902;
                }
    // Phone Mixer chrome: reject malformed touch coordinates and preserve
    // exclusive boundaries after rotation. No ghost minimize/maximize hit.
    for (int titleHeight : { 1, 31, 32, 44, 96 })
    {
        const auto hit = [titleHeight](float x, float y) {
            return DAW::mobile::phoneMixerLeftChromeButtonAt(
                x, y, 14, 12, 8, titleHeight);
        };
        if (hit(29.999f, 0.0f) != 1 || hit(30.0f, 0.0f) != 2
            || hit(60.0f, 0.0f) != 0)
            return 256;
        if (hit(20.0f, static_cast<float>(titleHeight)) != 0
            || hit(40.0f, -0.001f) != 0)
            return 257;
        constexpr float nan = std::numeric_limits<float>::quiet_NaN();
        constexpr float inf = std::numeric_limits<float>::infinity();
        if (hit(nan, 1.0f) != 0 || hit(inf, 1.0f) != 0
            || hit(-inf, 1.0f) != 0 || hit(20.0f, nan) != 0
            || hit(20.0f, inf) != 0 || hit(20.0f, -inf) != 0)
            return 258;
    }
    // Exhaustive compact Mixer toolbar hit-map across portrait resize widths.
    // Every visible control must remain fully tappable, non-overlapping, and
    // within the 32-high title region; hidden actions must not leave hit zones.
    for (int width = 0; width <= 320; ++width)
        for (int height : { 0, 31, 32, 33, 48, 64 })
        {
            const auto layout = DAW::mobile::phoneMixerToolbarLayout(width, height);
            if (layout.count < 0 || layout.count > 4)
                return 251;
            if (height < 32 && layout.count != 0)
                return 252;
            for (int i = 0; i < layout.count; ++i)
            {
                const auto bounds = layout.buttons[i].bounds;
                if (!inside(bounds, width, height)
                    || bounds.width != 44 || bounds.height != 32)
                    return 253;
                if (i > 0)
                {
                    const auto prev = layout.buttons[i - 1].bounds;
                    if (static_cast<long long>(prev.x) + prev.width + 4 > bounds.x)
                        return 254;
                }
            }
            if (layout.count > 0 && layout.count < 3
                && layout.buttons[layout.count - 1].action != DAW::mobile::phoneMixerOverflow)
                return 255;
        }
    // Toolbar breakpoints must preserve action identity across rotation and
    // split-screen resizing. A hidden FX/Reset action must not silently become
    // another button; the overflow control must remain the last visible one.
    for (int width : { 45, 46, 93, 94, 141, 142, 393, 852 })
    {
        const auto layout = DAW::mobile::phoneMixerToolbarLayout(width, 32);
        const int expectedCount = width < 46 ? 0 : width < 94 ? 1
                                : width < 142 ? 2 : 3;
        if (layout.count != expectedCount)
            return 259;
        for (int i = 0; i < layout.count; ++i)
        {
            const auto expectedAction = expectedCount == 3
                ? (i == 0 ? DAW::mobile::phoneMixerBrowser
                   : i == 1 ? DAW::mobile::phoneMixerFXChain
                            : DAW::mobile::phoneMixerReset)
                : (i == layout.count - 1 ? DAW::mobile::phoneMixerOverflow
                                         : DAW::mobile::phoneMixerBrowser);
            if (layout.buttons[i].action != expectedAction)
                return 260;
        }
    }
    // Platform policy gate: phone Arrangement hides desktop scroll/zoom chrome
    // while retaining both scroll axes; iPad/PC/Mac keep desktop chrome.
    // The wheel event must be consumed only once on phones.
    constexpr auto phoneChrome = DAW::mobile::timelineViewportChrome(true);
    constexpr auto desktopChrome = DAW::mobile::timelineViewportChrome(false);
    static_assert(!phoneChrome.showVerticalBar && !phoneChrome.showHorizontalBar
                  && phoneChrome.allowVerticalScrollWithoutBar
                  && phoneChrome.allowHorizontalScrollWithoutBar
                  && !phoneChrome.showCornerZoom);
    static_assert(desktopChrome.showVerticalBar && desktopChrome.showHorizontalBar
                  && !desktopChrome.allowVerticalScrollWithoutBar
                  && !desktopChrome.allowHorizontalScrollWithoutBar
                  && desktopChrome.showCornerZoom);
    static_assert(!DAW::mobile::desktopRestoreBubbleVisible(true));
    static_assert(DAW::mobile::desktopRestoreBubbleVisible(false));

    // The test oracle itself must reject overflowed restored window edges.
    // A 32-bit addition here could wrap and falsely accept an offscreen panel.
    static_assert(!inside({ std::numeric_limits<int>::max(), 0, 20, 20 },
                          std::numeric_limits<int>::max(), 100));
    static_assert(!inside({ 0, std::numeric_limits<int>::max(), 20, 20 },
                          100, std::numeric_limits<int>::max()));
    static_assert(!inside({ 0, 0, -1, 20 }, 100, 100));
    static_assert(inside({ 0, 0, 100, 100 }, 100, 100));
    // A zero-area viewport has no actionable hit region. Reject a panel
    // displaced by one pixel on either edge, including INT_MAX dimensions.
    static_assert(inside({ 0, 0, 0, 0 }, 0, 0));
    static_assert(!inside({ 1, 0, 0, 0 }, 0, 0));
    static_assert(!inside({ 0, 1, 0, 0 }, 0, 0));
    static_assert(inside({ std::numeric_limits<int>::max() - 1, 0, 1, 1 },
                         std::numeric_limits<int>::max(), 1));
    static_assert(!inside({ std::numeric_limits<int>::max() - 1, 0, 2, 1 },
                          std::numeric_limits<int>::max(), 1));
    // Android source IDs are opaque signed integers, not small touch-slot
    // indices. Extreme IDs and a duplicate release must never arm another
    // floating-panel launcher while the original finger is still down.
    for (int first : { std::numeric_limits<int>::min(),
                       std::numeric_limits<int>::max() })
    {
        DAW::mobile::PhoneTransportTapState taps;
        const int second = first == std::numeric_limits<int>::min()
            ? std::numeric_limits<int>::max() : std::numeric_limits<int>::min();
        taps.begin(1, first);
        taps.begin(2, second);
        // Must execute in Release/NDEBUG too: duplicate and out-of-order
        // releases must not launch a phone panel from the wrong source.
        if (taps.release(second, 2, 0, 0))
            return 48;
        if (taps.release(second, 2, 0, 0))
            return 49;
        if (taps.release(first, 1, 0, 0))
            return 50;
        taps.begin(3, second);
        if (!taps.release(second, 3, 0, 0))
            return 51;
    }
    // More simultaneous touch sources than the fixed + overflow arrays can
    // represent must fail closed. A late mouseUp must not launch a panel,
    // even after the tracked contacts have lifted; explicit reset recovers.
    {
        DAW::mobile::PhoneTransportTapState taps;
        constexpr int contacts =
            DAW::mobile::PhoneTransportTapState::maxTrackedSources
            + DAW::mobile::PhoneTransportTapState::maxOverflowSources + 1;
        for (int source = 0; source < contacts; ++source)
            taps.begin(1, source);
        for (int source = contacts - 1; source >= 0; --source)
            if (taps.release(source, 1, 0, 0))
                return 45;
        taps.begin(2, 1000);
        if (taps.release(1000, 2, 0, 0))
            return 46;
        taps.invalidate();
        taps.begin(2, 1000);
        if (!taps.release(1000, 2, 0, 0))
            return 47;
    }
    // Boundary regression for compact phone Mixer toolbar: a one-unit
    // resize must not expose an unreachable action or remove Overflow.
    // These exact thresholds matter when portrait split-screen changes width.
    for (int width : { 0, 45, 46, 93, 94, 141, 142, 143 })
    {
        const auto layout = DAW::mobile::phoneMixerToolbarLayout(width, 32);
        const int expectedCount = width < 46 ? 0 : width < 94 ? 1
                                : width < 142 ? 2 : 3;
        if (layout.count != expectedCount)
            return 30;
        if (layout.count > 0)
        {
            const auto lastAction = layout.buttons[layout.count - 1].action;
            if (lastAction != (width < 142 ? DAW::mobile::phoneMixerOverflow
                                           : DAW::mobile::phoneMixerReset))
                return 31;
        }
    }
    // Portrait Mixer toolbar must never expose two overlapping hit regions,
    // including its overflow replacement on narrow phones.
    for (int width = 0; width <= 220; ++width)
    {
        const auto layout = DAW::mobile::phoneMixerToolbarLayout(width, 32);
        if (layout.count > 0)
        {
            const auto last = layout.buttons[layout.count - 1].bounds;
            if (last.x < 0 || last.x + last.width > width)
                return 1;
        }
        for (int i = 0; i < layout.count; ++i)
        {
            const auto a = layout.buttons[i].bounds;
            if (a.width != 44 || a.height != 32 || a.x < 0)
                return 2;
            for (int j = i + 1; j < layout.count; ++j)
            {
                const auto b = layout.buttons[j].bounds;
                if (a.x + a.width > b.x)
                    return 3;
            }
        }
        const auto shortLayout = DAW::mobile::phoneMixerToolbarLayout(width, 31);
        if (shortLayout.count != 0)
            return 4;
    }
    // Restored/corrupt viewport dimensions can reach the geometry helper
    // before JUCE has completed a rotation. Keep action counts and bounds
    // valid even at signed integer extremes (also in Release builds).
    constexpr auto extremeToolbar = DAW::mobile::phoneMixerToolbarLayout(
        std::numeric_limits<int>::max(), std::numeric_limits<int>::max());
    static_assert(extremeToolbar.count == 3);
    static_assert(extremeToolbar.buttons[2].action == DAW::mobile::phoneMixerReset);
    static_assert(static_cast<long long>(extremeToolbar.buttons[2].bounds.y)
                  + extremeToolbar.buttons[2].bounds.height
                  <= std::numeric_limits<int>::max());
    static_assert(DAW::mobile::phoneMixerToolbarLayout(-1, 32).count == 0);
    static_assert(DAW::mobile::phoneMixerToolbarLayout(142, -1).count == 0);

    // Rotation and title-bar resizing can increase toolbar height without
    // changing its width. Every hit rectangle must remain vertically bounded,
    // and the action set must not depend on spare vertical space.
    for (int width = 0; width <= 220; ++width)
        for (int height : { 0, 1, 31, 32, 33, 44, 64, 96 })
        {
            const auto layout = DAW::mobile::phoneMixerToolbarLayout(width, height);
            const auto baseline = DAW::mobile::phoneMixerToolbarLayout(width, 32);
            if (layout.count != (height < 32 ? 0 : baseline.count))
                return 5;
            for (int i = 0; i < layout.count; ++i)
            {
                const auto b = layout.buttons[i].bounds;
                if (b.y < 0 || b.height != 32 || b.y + b.height > height
                    || b.x < 0 || b.x + b.width > width
                    || layout.buttons[i].action != baseline.buttons[i].action)
                    return 6;
            }
        }
    // Adversarial hit-target geometry across rotation-sized title bars: a
    // taller title must centre every target, preserve 1-unit edge insets,
    // and leave at least the documented 4-unit gap between touch targets.
    // Check action identity too: overflow must be last, never duplicated.
    for (int width = 0; width <= 220; ++width)
        for (int height : { 32, 33, 44, 63, 96 })
        {
            const auto layout = DAW::mobile::phoneMixerToolbarLayout(width, height);
            for (int i = 0; i < layout.count; ++i)
            {
                const auto button = layout.buttons[i];
                if (button.bounds.x < 1
                    || button.bounds.y != (height - 32) / 2
                    || button.bounds.x + button.bounds.width > width - 1)
                    return 7;
                if (i > 0
                    && button.bounds.x - (layout.buttons[i - 1].bounds.x
                                          + layout.buttons[i - 1].bounds.width) < 4)
                    return 8;
                const auto expected = layout.count == 3
                    ? (i == 0 ? DAW::mobile::phoneMixerBrowser
                       : i == 1 ? DAW::mobile::phoneMixerFXChain
                                : DAW::mobile::phoneMixerReset)
                    : (i == layout.count - 1 ? DAW::mobile::phoneMixerOverflow
                       : DAW::mobile::phoneMixerBrowser);
                if (button.action != expected)
                    return 9;
            }
        }
    // Landscape / unfolded phone widths: resizing must not introduce a fourth
    // action, lose Reset, or place a target beyond the available toolbar.
    // Earlier sweeps ended at 220, below common landscape toolbar widths.
    for (int width = 221; width <= 1200; width += 7)
        for (int height : { 32, 44, 64 })
        {
            const auto layout = DAW::mobile::phoneMixerToolbarLayout(width, height);
            if (layout.count != 3)
                return 10;
            for (int i = 0; i < layout.count; ++i)
            {
                const auto b = layout.buttons[i].bounds;
                if (b.x < 1 || b.y < 0 || b.width != 44 || b.height != 32
                    || b.x + b.width > width - 1 || b.y + b.height > height)
                    return 11;
                const auto expected = i == 0 ? DAW::mobile::phoneMixerBrowser
                    : i == 1 ? DAW::mobile::phoneMixerFXChain
                             : DAW::mobile::phoneMixerReset;
                if (layout.buttons[i].action != expected)
                    return 12;
                // A wide toolbar must keep the same 4-unit touch separation
                // and centre its targets after a portrait/landscape resize.
                if (b.y != (height - 32) / 2
                    || (i > 0 && b.x - (layout.buttons[i - 1].bounds.x
                                        + layout.buttons[i - 1].bounds.width) < 4))
                    return 13;
            }
        }
    // The stepped sweep above skips its upper endpoint: test it explicitly.
    static_assert(DAW::mobile::phoneMixerToolbarLayout(1200, 32).count == 3);
    // Exact narrow-width transitions: never silently drop FX/Reset without
    // offering Overflow, and never expose an action outside the title bar.
    // These compile-time checks remain active in Release/NDEBUG builds.
    constexpr auto tooNarrow = DAW::mobile::phoneMixerToolbarLayout(45, 32);
    constexpr auto firstFit = DAW::mobile::phoneMixerToolbarLayout(46, 32);
    constexpr auto twoFit = DAW::mobile::phoneMixerToolbarLayout(94, 32);
    constexpr auto justShort = DAW::mobile::phoneMixerToolbarLayout(141, 32);
    constexpr auto allFit = DAW::mobile::phoneMixerToolbarLayout(142, 32);
    static_assert(tooNarrow.count == 0);
    static_assert(firstFit.count == 1
                  && firstFit.buttons[0].action == DAW::mobile::phoneMixerOverflow);
    static_assert(twoFit.count == 2
                  && twoFit.buttons[0].action == DAW::mobile::phoneMixerBrowser
                  && twoFit.buttons[1].action == DAW::mobile::phoneMixerOverflow);
    // At 141 units, three 44-wide targets plus two 4-unit gaps and
    // two 1-unit insets require 142 units: keep Browser + Overflow.
    static_assert(justShort.count == 2
                  && justShort.buttons[0].action == DAW::mobile::phoneMixerBrowser
                  && justShort.buttons[1].action == DAW::mobile::phoneMixerOverflow);
    static_assert(allFit.count == 3
                  && allFit.buttons[0].action == DAW::mobile::phoneMixerBrowser
                  && allFit.buttons[1].action == DAW::mobile::phoneMixerFXChain
                  && allFit.buttons[2].action == DAW::mobile::phoneMixerReset);
    static_assert(allFit.buttons[2].bounds.x + allFit.buttons[2].bounds.width <= 142);
    static_assert(DAW::mobile::phoneMixerToolbarLayout(142, 31).count == 0);
    // Verify both sides of each action-set threshold after rotation/resizing.
    // These checks also execute in Release, unlike runtime assert().
    static_assert(DAW::mobile::phoneMixerToolbarLayout(0, 32).count == 0);
    static_assert(DAW::mobile::phoneMixerToolbarLayout(93, 32).count == 1);
    static_assert(DAW::mobile::phoneMixerToolbarLayout(95, 32).count == 2);
    static_assert(DAW::mobile::phoneMixerToolbarLayout(140, 32).count == 2);
    static_assert(DAW::mobile::phoneMixerToolbarLayout(143, 32).count == 3);
    static_assert(DAW::mobile::phoneMixerToolbarLayout(220, 32).count == 3);


    // Rotation/restore regression: a 32-high Mixer toolbar must not expose
    // partially clipped controls, even at extreme width or height.
    // Verify the exact action transition at every narrow threshold.
    for (int w = 0; w <= 160; ++w)
    {
        const auto layout = DAW::mobile::phoneMixerToolbarLayout(w, 32);
        const int expected = w < 46 ? 0 : w < 94 ? 1 : w < 142 ? 2 : 3;
        if (layout.count != expected)
            return 13;
        for (int i = 0; i < layout.count; ++i)
        {
            const auto& b = layout.buttons[i].bounds;
            if (b.x < 0 || b.y != 0 || b.width != 44 || b.height != 32
                || static_cast<long long>(b.x) + b.width > w)
                return 14;
        }
    }
    // In short split-screen title bars, zero buttons are valid; a partial
    // button must never be made clickable.
    for (int h = 0; h < 32; ++h)
        if (DAW::mobile::phoneMixerToolbarLayout(142, h).count != 0)
            return 15;

    // Adversarial toolbar hit geometry: across rotation/split-screen widths,
    // no two Mixer actions may claim the same touch point. The overflow
    // action must be the last visible target, never a Send Matrix launcher.
    for (int w = 0; w <= 600; ++w)
    {
        const auto layout = DAW::mobile::phoneMixerToolbarLayout(w, 32);
        if (layout.count < 0 || layout.count > 3)
            return 16;
        for (int i = 0; i < layout.count; ++i)
        {
            const auto& button = layout.buttons[i];
            if (!inside(button.bounds, w, 32))
                return 17;
            if (button.action == DAW::mobile::phoneMixerOverflow
                && i != layout.count - 1)
                return 18;
            for (int j = i + 1; j < layout.count; ++j)
            {
                const auto& other = layout.buttons[j].bounds;
                const long long right = static_cast<long long>(button.bounds.x)
                                      + button.bounds.width;
                const long long otherRight = static_cast<long long>(other.x)
                                           + other.width;
                if (button.bounds.x < otherRight && other.x < right
                    && button.bounds.y < other.y + other.height
                    && other.y < button.bounds.y + button.bounds.height)
                    return 19;
            }
        }
    }

    // Portrait and landscape phones hide desktop scrollbars/corner zoom
    // without disabling setViewPosition() navigation; iPad/PC/Mac retain it.
    // Reuse the phoneChrome/desktopChrome constants declared above.
    static_assert(!phoneChrome.showVerticalBar && !phoneChrome.showHorizontalBar);
    static_assert(phoneChrome.allowVerticalScrollWithoutBar
                  && phoneChrome.allowHorizontalScrollWithoutBar);
    static_assert(!phoneChrome.showCornerZoom);
    static_assert(desktopChrome.showVerticalBar && desktopChrome.showHorizontalBar);
    static_assert(!desktopChrome.allowVerticalScrollWithoutBar
                  && !desktopChrome.allowHorizontalScrollWithoutBar);
    static_assert(desktopChrome.showCornerZoom);
    // Keep runtime viewport chrome checks active in Release/NDEBUG builds.
    if (DAW::mobile::timelineViewportChrome(true).showCornerZoom)
        return 78;
    if (!DAW::mobile::timelineViewportChrome(false).showCornerZoom)
        return 79;

    // Phone Arrangement must consume each wheel gesture once, even with
    // hidden scrollbars; desktop/iPad keep their original JUCE wheel path.
    using DAW::mobile::timelineWheelClampedPosition;
    using DAW::mobile::timelinePhoneWheelIntent;
    // Horizontal trackpad gestures must not be lost without Shift; a
    // Shift+vertical wheel must also pan horizontally on external keyboards.
    static_assert(timelinePhoneWheelIntent(false, 0.75f, 0.0f).horizontal);
    static_assert(timelinePhoneWheelIntent(false, 0.75f, 0.0f).delta == 0.75f);
    static_assert(!timelinePhoneWheelIntent(false, 0.0f, -0.5f).horizontal);
    static_assert(timelinePhoneWheelIntent(false, 0.0f, -0.5f).delta == -0.5f);
    static_assert(timelinePhoneWheelIntent(true, 0.0f, -0.5f).horizontal);
    static_assert(timelinePhoneWheelIntent(true, 0.0f, -0.5f).delta == -0.5f);
    static_assert(timelinePhoneWheelIntent(false, 0.9f, 0.2f).horizontal);
    static_assert(!timelinePhoneWheelIntent(false, 0.2f, 0.9f).horizontal);
    static_assert(timelinePhoneWheelIntent(false, 0.2f, 0.9f).delta == 0.9f);
    static_assert(timelinePhoneWheelIntent(true, 0.2f, 0.9f).delta == 0.2f);
    static_assert(!timelinePhoneWheelIntent(false, 0.0f, 0.0f).horizontal);
    // Regression: extreme/invalid touchpad wheel values cannot create
    // runaway viewport-relative jumps or hide a valid other-axis gesture.
    static_assert(DAW::mobile::timelinePhoneBoundWheelDelta(2.5f) == 1.0f);
    static_assert(DAW::mobile::timelinePhoneBoundWheelDelta(-2.5f) == -1.0f);
    static_assert(DAW::mobile::timelinePhoneBoundWheelDelta(0.25f) == 0.25f);
    static_assert(DAW::mobile::timelinePhoneBoundWheelDelta(
        std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    static_assert(timelinePhoneWheelIntent(false, 50.0f, 0.0f).delta == 1.0f);
    static_assert(timelinePhoneWheelIntent(false, 50.0f, 20.0f).horizontal);
    static_assert(timelinePhoneWheelIntent(false, 50.0f, 20.0f).delta == 1.0f);
    static_assert(!timelinePhoneWheelIntent(false, 20.0f, 50.0f).horizontal);
    static_assert(timelinePhoneWheelIntent(false, 20.0f, 50.0f).delta == 1.0f);
    static_assert(!timelinePhoneWheelIntent(false,
        std::numeric_limits<float>::infinity(), 20.0f).horizontal);
    static_assert(timelinePhoneWheelIntent(false,
        std::numeric_limits<float>::infinity(), 20.0f).delta == 1.0f);
    static_assert(timelinePhoneWheelIntent(false, 0.0f, -50.0f).delta == -1.0f);
    static_assert(timelinePhoneWheelIntent(true, 0.0f, -50.0f).delta == -1.0f);
    static_assert(timelinePhoneWheelIntent(false,
        std::numeric_limits<float>::quiet_NaN(), 0.4f).delta == 0.4f);
    // Infinite wheel samples are invalid, not full-speed pan commands.
    static_assert(DAW::mobile::timelinePhoneBoundWheelDelta(
        std::numeric_limits<float>::infinity()) == 0.0f);
    static_assert(DAW::mobile::timelinePhoneBoundWheelDelta(
        -std::numeric_limits<float>::infinity()) == 0.0f);
    static_assert(timelinePhoneWheelIntent(false,
        std::numeric_limits<float>::infinity(), 0.0f).delta == 0.0f);
    static_assert(timelinePhoneWheelIntent(false, 0.0f,
        -std::numeric_limits<float>::infinity()).delta == 0.0f);
    static_assert(timelinePhoneWheelIntent(true,
        std::numeric_limits<float>::infinity(), 0.4f).delta == 0.4f);

    // Zooming changes the viewed component size even when the viewport itself
    // is unchanged. Do not carry subpixel wheel movement across that zoom.
    DAW::mobile::TimelinePhoneWheelCarryState zoomCarry;
    zoomCarry.observeContentSize(2000, 1200);
    zoomCarry.observeContentScale(100.0, 60.0);
    zoomCarry.x = -0.8;
    zoomCarry.y = 0.6;
    zoomCarry.observeContentSize(2000, 1200); // no zoom: retain fine motion
    if (!(zoomCarry.x == -0.8 && zoomCarry.y == 0.6))
        return 80;
    zoomCarry.observeContentScale(100.0, 60.0); // unchanged zoom retains carry
    if (!(zoomCarry.x == -0.8 && zoomCarry.y == 0.6))
        return 81;
    // At minimum content width or integer rounding, zoom changes but size
    // stays identical: the old fractional wheel remainder must be discarded.
    zoomCarry.observeContentScale(125.0, 60.0);
    if (!(zoomCarry.x == 0.0 && zoomCarry.y == 0.0))
        return 82;
    zoomCarry.x = 0.7;
    zoomCarry.y = -0.3;
    zoomCarry.observeContentScale(125.0, 70.0); // physical lane zoom
    if (!(zoomCarry.x == 0.0 && zoomCarry.y == 0.0))
        return 83;
    zoomCarry.x = -0.8;
    zoomCarry.y = 0.6;
    zoomCarry.observeContentSize(4000, 1200); // horizontal zoom
    if (!(zoomCarry.x == 0.0 && zoomCarry.y == 0.0))
        return 84;
    zoomCarry.y = -0.4;
    zoomCarry.observeContentSize(4000, 1800); // lane height/vertical zoom
    if (!(zoomCarry.x == 0.0 && zoomCarry.y == 0.0))
        return 85;
    zoomCarry.x = 0.5;
    zoomCarry.reset(); // rotation or presentation change
    if (!(zoomCarry.x == 0.0 && zoomCarry.y == 0.0))
        return 86;
    zoomCarry.observeContentSize(4000, 1800);
    if (!(zoomCarry.x == 0.0 && zoomCarry.y == 0.0))
        return 87;

    // A stream of high-resolution wheel ticks must move eventually instead
    // of each fractional pixel being rounded to zero and discarded.
    constexpr auto smallDesktopWheel = DAW::mobile::timelineWheelPixelMotion(120.0, -0.005f, 0.0);
    static_assert(smallDesktopWheel.pixels == 0);
    static_assert(DAW::mobile::timelineWheelPixelMotion(
        120.0, -0.005f, smallDesktopWheel.remainder).pixels == 1);
    static_assert(DAW::mobile::timelineWheelPixelMotion(120.0, -0.5f, 0.0).pixels == 60);

    constexpr auto fine1 = DAW::mobile::timelinePhoneWheelPixelMotion(400, 0.001f, 0.0);
    constexpr auto fine2 = DAW::mobile::timelinePhoneWheelPixelMotion(400, 0.001f, fine1.remainder);
    constexpr auto fine3 = DAW::mobile::timelinePhoneWheelPixelMotion(400, 0.001f, fine2.remainder);
    constexpr auto fine4 = DAW::mobile::timelinePhoneWheelPixelMotion(400, 0.001f, fine3.remainder);
    static_assert(fine1.pixels == 0 && fine2.pixels == 0 && fine3.pixels == 0);
    static_assert(fine4.pixels == -1);
    static_assert(fine4.remainder < 0.0 && fine4.remainder > -1.0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(400, -0.01f, 0.0).pixels == 2);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(0, 1.0f, 0.9).pixels == 0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(0, 1.0f, 0.9).remainder == 0.0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(400, 0.0f, 0.5).remainder == 0.5);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, std::numeric_limits<float>::infinity(), 0.0).pixels == 0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, -std::numeric_limits<float>::infinity(), 0.0).pixels == 0);
    // Corrupt wheel carry must not overflow integer conversion or move the
    // viewport after a rotation/restore. Valid fractional carry is preserved.
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.0f, std::numeric_limits<double>::quiet_NaN()).pixels == 0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.0f, std::numeric_limits<double>::quiet_NaN()).remainder == 0.0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.0f, std::numeric_limits<double>::infinity()).remainder == 0.0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.0f, -std::numeric_limits<double>::infinity()).remainder == 0.0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.0f, std::numeric_limits<double>::max()).pixels == 0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.0f, 1.0).remainder == 0.0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.0f, -1.0).remainder == 0.0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.01f, std::numeric_limits<double>::max()).pixels == -2);
    // A direction reversal must not first consume old subpixel carry.
    // Without the reset this positive fine tick would remain negative.
    constexpr auto reversed = DAW::mobile::timelinePhoneWheelPixelMotion(
        400, -0.001f, -0.9);
    static_assert(reversed.pixels == 0 && reversed.remainder > 0.0);
    constexpr auto reversedAgain = DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.001f, 0.9);
    static_assert(reversedAgain.pixels == 0 && reversedAgain.remainder < 0.0);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        400, 0.0f, -0.5).remainder == -0.5);
    static_assert(DAW::mobile::timelinePhoneWheelPixelMotion(
        std::numeric_limits<int>::max(), 1.0f, 0.0).pixels < 0);

    // Release-active adversarial Arrangement wheel sweep: fractional carry
    // must remain bounded after rapid portrait/landscape viewport changes.
    // This checks both directions, zero-width views and stale restored carry.
    for (int span : { -1, 0, 1, 393, 852, 1200 })
        for (float delta : { -2.0f, -0.001f, 0.0f, 0.001f, 2.0f })
            for (double carry : { -2.0, -0.9, 0.0, 0.9, 2.0 })
            {
                const auto motion = DAW::mobile::timelinePhoneWheelPixelMotion(
                    span, delta, carry);
                if (!(motion.remainder > -1.0 && motion.remainder < 1.0))
                    return 240;
                if (span <= 0 && (motion.pixels != 0 || motion.remainder != 0.0))
                    return 241;
                if (span > 0 && delta > 0.0f && motion.pixels > 0)
                    return 242;
                if (span > 0 && delta < 0.0f && motion.pixels < 0)
                    return 243;
            }

    // Rotation/resize invariant: scrolling to either Arrangement boundary
    // must stay clamped even when restored positions and wheel steps are
    // corrupted. Exercise this at runtime so Release/NDEBUG also checks it.
    for (int content : { 0, 1, 393, 852, 2000 })
        for (int viewport : { 0, 1, 393, 852, 2000 })
            for (int restored : { -1000000, -1, 0, 1, 1000000 })
                for (int step : { -1000000, -1, 0, 1, 1000000 })
                {
                    const int result = DAW::mobile::timelineWheelClampedPosition(
                        restored, content, viewport, step);
                    const int maximum = content > viewport ? content - viewport : 0;
                    if (result < 0 || result > maximum)
                        return 244;
                    if (content <= viewport && result != 0)
                        return 245;
                }

    // A wheel gesture must be monotonic relative to the clamped restored
    // position, even when rotation changes the visible Arrangement width.
    // Zero wheel motion must not move the restored viewport unexpectedly.
    for (int content : { 0, 1, 393, 852, 2000 })
        for (int viewport : { 0, 1, 393, 852, 2000 })
            for (int restored : { -1000000, -1, 0, 1, 1000000 })
            {
                const int baseline = DAW::mobile::timelineWheelClampedPosition(
                    restored, content, viewport, 0);
                if (DAW::mobile::timelineWheelClampedPosition(
                        baseline, content, viewport, 0) != baseline)
                    return 246;
                for (int step : { -1000000, -1, 1, 1000000 })
                {
                    const int moved = DAW::mobile::timelineWheelClampedPosition(
                        restored, content, viewport, step);
                    if ((step < 0 && moved > baseline)
                        || (step > 0 && moved < baseline))
                        return 247;
                }
            }

    // Edge-clamped subpixel gestures should be discarded immediately,
    // including content smaller than its viewport and invalid deltas.
    using DAW::mobile::timelinePhoneWheelBlockedAtEdge;
    static_assert(timelinePhoneWheelBlockedAtEdge(0, 2000, 400, 0.001f));
    static_assert(!timelinePhoneWheelBlockedAtEdge(0, 2000, 400, -0.001f));
    static_assert(timelinePhoneWheelBlockedAtEdge(1600, 2000, 400, -0.001f));
    static_assert(!timelinePhoneWheelBlockedAtEdge(1600, 2000, 400, 0.001f));
    static_assert(!timelinePhoneWheelBlockedAtEdge(200, 2000, 400, 0.001f));
    static_assert(timelinePhoneWheelBlockedAtEdge(0, 200, 400, 0.001f));
    static_assert(timelinePhoneWheelBlockedAtEdge(0, 0, 400, 0.001f));
    static_assert(!timelinePhoneWheelBlockedAtEdge(0, 2000, 400, 0.0f));
    static_assert(!timelinePhoneWheelBlockedAtEdge(0, 2000, 400,
        std::numeric_limits<float>::quiet_NaN()));

    static_assert(timelineWheelClampedPosition(200, 2000, 400, 120) == 320);
    static_assert(timelineWheelClampedPosition(200, 2000, 400, -300) == 0);
    static_assert(timelineWheelClampedPosition(1500, 2000, 400, 300) == 1600);
    static_assert(timelineWheelClampedPosition(400, 400, 400, 50) == 0);
    static_assert(timelineWheelClampedPosition(400, 400, 0, 50) == 0);
    static_assert(timelineWheelClampedPosition(400, 0, 200, 50) == 0);
    static_assert(timelineWheelClampedPosition(
        std::numeric_limits<int>::max(), std::numeric_limits<int>::max(),
        400, std::numeric_limits<int>::max()) == std::numeric_limits<int>::max() - 400);
    static_assert(timelineWheelClampedPosition(
        std::numeric_limits<int>::min(), std::numeric_limits<int>::max(),
        400, std::numeric_limits<int>::min()) == 0);
    for (int content : { 1, 200, 400, 2000 })
        for (int view : { 1, 200, 400, 1000 })
            for (int current : { -1000000, 0, 150, 1000000 })
                for (int step : { -1000000, -1, 0, 1, 1000000 })
                {
                    const int result = timelineWheelClampedPosition(
                        current, content, view, step);
                    // Keep Arrangement wheel bounds checked in Release/NDEBUG.
                    if (result < 0)
                        return 60;
                    if (result > (content > view ? content - view : 0))
                        return 61;
                }

    // Mobile scrolling must not stop around ruler bar 15 (~28 s at 120 BPM).
    // A long recording has a ten-minute virtual timeline before it writes
    // any file; moving past the original 30-second edge cannot clamp.
    using DAW::mobile::timelinePhonePlaybackExtentSeconds;
    static_assert(timelinePhonePlaybackExtentSeconds(30.0, 0.0) == 600.0);
    static_assert(timelinePhonePlaybackExtentSeconds(30.0, 28.0) == 600.0);
    static_assert(timelinePhonePlaybackExtentSeconds(30.0, 60.0) == 600.0);
    static_assert(timelinePhonePlaybackExtentSeconds(30.0, 480.0) == 600.0);
    static_assert(timelinePhonePlaybackExtentSeconds(30.0, 481.0) == 1081.0);
    static_assert(timelinePhonePlaybackExtentSeconds(2000.0, 20.0) == 2000.0);
    static_assert(timelinePhonePlaybackExtentSeconds(2000.0, 1880.0) == 2000.0);
    static_assert(timelinePhonePlaybackExtentSeconds(2000.0, 1881.0) == 2481.0);
    static_assert(timelinePhonePlaybackExtentSeconds(30.0, -1.0) == 600.0);
    static_assert(timelinePhonePlaybackExtentSeconds(30.0,
        std::numeric_limits<double>::quiet_NaN()) == 600.0);
    static_assert(timelinePhonePlaybackExtentSeconds(30.0,
        std::numeric_limits<double>::infinity()) == 600.0);
    static_assert(timelinePhonePlaybackExtentSeconds(30.0,
        std::numeric_limits<double>::max()) == 600.0);

    // Playback/REC can run for eight minutes without ANY structural
    // resize at all. When near the preallocated end, reserve another ten
    // minutes in one transaction, rather than the old 30s chunks.
    for (int tick = 0; tick <= 9600; ++tick) // 0..480s at 20 Hz
        if (timelinePhonePlaybackExtentSeconds(30.0,
                static_cast<double>(tick) / 20.0) != 600.0)
            return 88;
    double phoneExtent = timelinePhonePlaybackExtentSeconds(30.0, 0.0);
    int refreshes = 0;
    for (int tick = 0; tick < 24000; ++tick) // 20 min at 20 transport ticks/s
    {
        const double playhead = static_cast<double>(tick) / 20.0;
        if (playhead + DAW::mobile::kTimelinePhoneGrowthWarningSeconds > phoneExtent)
        {
            phoneExtent = timelinePhonePlaybackExtentSeconds(30.0, playhead);
            ++refreshes;
        }
    }
    if (refreshes > 2) // Old 30s chunks repeatedly resized the Viewport.
        return 89;
    if (phoneExtent < 1200.0)
        return 90;

    // Regression: closing Sends or the floating Mixer must not resurrect
    // desktop draggable launchers over the phone Arrangement. The desktop
    // restore affordance remains available for iPad/Windows/macOS.
    using DAW::mobile::desktopRestoreBubbleVisible;
    static_assert(!desktopRestoreBubbleVisible(true));
    static_assert(desktopRestoreBubbleVisible(false));
    if (desktopRestoreBubbleVisible(true)
        || !desktopRestoreBubbleVisible(false))
        return 91;
    // The painted 30x30 close orb gets a 44x44 touch target on phones.
    constexpr auto closePortrait = phoneCloseTouchBounds(360, 420);
    static_assert(closePortrait.x == 313 && closePortrait.y == 3
                  && closePortrait.width == 44 && closePortrait.height == 44
                  && inside(closePortrait, 360, 420));
    constexpr auto closeLandscape = phoneCloseTouchBounds(360, 80);
    static_assert(closeLandscape.width == 44 && closeLandscape.height == 44
                  && inside(closeLandscape, 360, 80));
    constexpr auto closeTiny = phoneCloseTouchBounds(27, 20);
    static_assert(closeTiny.width == 27 && closeTiny.height == 20
                  && inside(closeTiny, 27, 20));
    constexpr auto closeZero = phoneCloseTouchBounds(0, 0);
    static_assert(closeZero.width == 0 && closeZero.height == 0);
    for (int w = 1; w <= 600; w += 7)
        for (int h = 1; h <= 500; h += 9)
        {
            const auto target = phoneCloseTouchBounds(w, h);
            // Keep close-button hit-area checks active in Release/NDEBUG.
            if (!inside(target, w, h))
                return 62;
            if (target.width != (w < 44 ? w : 44))
                return 63;
            if (target.height != (h < 44 ? h : 44))
                return 64;
        }

    // The Mixer hides the close traffic light. Expand the two 12x12 orbs
    // to adjacent 30x32 phone targets without moving the APEX title artwork.
    // The boundary at x=30 belongs ONLY to maximize, never both controls.
    // Desktop retains its original painted 12x12 hit regions.
    using DAW::mobile::phoneMixerLeftChromeButtonAt;
    static_assert(phoneMixerLeftChromeButtonAt(0.f, 0.f, 14, 12, 8, 32) == 1);
    static_assert(phoneMixerLeftChromeButtonAt(29.99f, 31.99f, 14, 12, 8, 32) == 1);
    static_assert(phoneMixerLeftChromeButtonAt(30.f, 16.f, 14, 12, 8, 32) == 2);
    static_assert(phoneMixerLeftChromeButtonAt(59.99f, 31.f, 14, 12, 8, 32) == 2);
    static_assert(phoneMixerLeftChromeButtonAt(-0.01f, 16.f, 14, 12, 8, 32) == 0);
    static_assert(phoneMixerLeftChromeButtonAt(60.f, 16.f, 14, 12, 8, 32) == 0);
    static_assert(phoneMixerLeftChromeButtonAt(20.f, -1.f, 14, 12, 8, 32) == 0);
    static_assert(phoneMixerLeftChromeButtonAt(40.f, 32.f, 14, 12, 8, 32) == 0);
    static_assert(phoneMixerLeftChromeButtonAt(20.f, 16.f, 14, 12, 8, 0) == 0);
    for (int x = -1; x <= 61; ++x)
    {
        const int hit = phoneMixerLeftChromeButtonAt(
            static_cast<float>(x), 16.f, 14, 12, 8, 32);
        if (hit != (x < 0 || x >= 60 ? 0 : x < 30 ? 1 : 2))
            return 74;
    }
    DAW::mobile::PhoneChromeTapState mixerChromeTap;
    mixerChromeTap.begin(101); // minimize
    if (mixerChromeTap.release(102, 0, 0)) // release on maximize
        return 75;
    mixerChromeTap.begin(102);
    mixerChromeTap.move(12, 0);
    mixerChromeTap.move(0, 0); // a swipe returning to the orb stays cancelled
    if (mixerChromeTap.release(102, 0, 0))
        return 76;
    mixerChromeTap.begin(102);
    if (!mixerChromeTap.release(102, 0, 0)) // stationary tap
        return 77;

    // The phone's Mixer/Sends/FX/Browser launchers must not cross-activate
    // when two fingers overlap, even if one returns to its starting point.
    DAW::mobile::PhoneTransportTapState phoneLauncherTap;
    phoneLauncherTap.begin(1, 7);
    if (!phoneLauncherTap.release(7, 1, 0, 0)) return 92; // stationary one-finger tap
    phoneLauncherTap.begin(1, 7);
    phoneLauncherTap.move(7, 20, 0);
    phoneLauncherTap.move(7, 0, 0);
    if (phoneLauncherTap.release(7, 1, 0, 0)) return 93; // swipe and return
    phoneLauncherTap.begin(2, 7);
    phoneLauncherTap.begin(3, 8); // second finger cancels both
    if (phoneLauncherTap.release(8, 3, 0, 0)) return 94;
    if (phoneLauncherTap.release(7, 2, 0, 0)) return 95;
    phoneLauncherTap.begin(4, 7);
    if (phoneLauncherTap.release(8, 4, 0, 0)) return 96; // wrong pointer
    if (phoneLauncherTap.release(7, 4, 0, 0)) return 97; // cannot re-arm after foreign up
    phoneLauncherTap.begin(4, 7);
    phoneLauncherTap.move(8, 0, 0); // foreign drag cancels
    // Release/NDEBUG must still execute release() to clear gesture state.
    if (phoneLauncherTap.release(7, 4, 0, 0))
        return 112;
    phoneLauncherTap.begin(4, 7);
    if (phoneLauncherTap.release(7, 3, 0, 0)) // wrong target
        return 113;
    phoneLauncherTap.begin(4, 7);
    phoneLauncherTap.invalidate(); // rotation or resize
    if (phoneLauncherTap.release(7, 4, 0, 0))
        return 114;
    // A non-launcher touch also occupies the Transport: a second finger
    // must not turn a previously ineligible gesture into a panel launch.
    phoneLauncherTap.begin(0, 7);
    phoneLauncherTap.begin(1, 8);
    // Release must consume each finger even when NDEBUG disables assert().
    if (phoneLauncherTap.release(8, 1, 0, 0)) return 118;
    if (phoneLauncherTap.release(7, 0, 0, 0)) return 119;
    phoneLauncherTap.begin(1, 7);
    if (!phoneLauncherTap.release(7, 1, 0, 0)) return 120;

    // A cancelled two-finger gesture stays blocked until BOTH fingers lift.
    // Evaluate releases in Release/NDEBUG as well as Debug.
    phoneLauncherTap.begin(1, 7);
    phoneLauncherTap.begin(2, 8);
    if (phoneLauncherTap.release(7, 1, 0, 0)) return 121;
    phoneLauncherTap.begin(3, 9); // third finger cannot re-arm
    if (phoneLauncherTap.release(9, 3, 0, 0)) return 122;
    if (phoneLauncherTap.release(8, 2, 0, 0)) return 123;
    phoneLauncherTap.begin(4, 7);
    if (!phoneLauncherTap.release(7, 4, 0, 0)) return 124;

    // Nine or ten contacts can coexist on Android. If only eight are
    // tracked, the state resets while the ninth is still down and an
    // unrelated new finger can accidentally open a floating panel.
    for (int source = 0; source < 10; ++source)
        phoneLauncherTap.begin(source == 0 ? 1 : 0, source);
    // Execute every release in Release/NDEBUG: assert() would skip the
    // transition and invalidate this multi-contact overflow regression.
    if (phoneLauncherTap.activeCount != 10) return 125;
    for (int source = 0; source < 8; ++source)
        if (phoneLauncherTap.release(source, 1, 0, 0)) return 126;
    if (phoneLauncherTap.activeCount != 2) return 127;
    phoneLauncherTap.begin(2, 12); // Must not re-arm while 8 and 9 remain.
    if (phoneLauncherTap.release(12, 2, 0, 0)) return 128;
    if (phoneLauncherTap.release(8, 1, 0, 0)) return 129;
    if (phoneLauncherTap.release(9, 1, 0, 0)) return 130;
    phoneLauncherTap.begin(4, 7);
    if (!phoneLauncherTap.release(7, 4, 0, 0)) return 131;

    // A 17th touch exceeds the fixed source-ID array. Releasing the first
    // sixteen must NOT re-arm a launcher while the overflow touch remains.
    for (int source = 0; source < 17; ++source)
        phoneLauncherTap.begin(source == 0 ? 1 : 0, source);
    // Keep overflow and release transitions executable under NDEBUG.
    if (phoneLauncherTap.activeCount != 16) return 132;
    if (phoneLauncherTap.overflowCount != 1) return 133;
    for (int source = 0; source < 16; ++source)
        if (phoneLauncherTap.release(source, 1, 0, 0)) return 134;
    if (phoneLauncherTap.activeCount != 0) return 135;
    if (phoneLauncherTap.overflowCount != 1) return 136;
    phoneLauncherTap.begin(2, 30);
    if (phoneLauncherTap.release(30, 2, 0, 0)) return 137;
    if (phoneLauncherTap.release(16, 0, 0, 0)) return 138;
    if (phoneLauncherTap.overflowCount != 0) return 139;
    phoneLauncherTap.begin(3, 7);
    if (!phoneLauncherTap.release(7, 3, 0, 0)) return 140;

    // Foreign and duplicate releases must not consume an overflow ID.
    for (int source = 0; source < 18; ++source)
        phoneLauncherTap.begin(source == 0 ? 1 : 0, source);
    // Overflow and duplicate releases must execute in NDEBUG builds too.
    if (phoneLauncherTap.overflowCount != 2) return 141;
    if (phoneLauncherTap.release(999, 0, 0, 0)) return 142;
    if (phoneLauncherTap.overflowCount != 2) return 143;
    if (phoneLauncherTap.release(16, 0, 0, 0)) return 144;
    if (phoneLauncherTap.overflowCount != 1) return 145;
    if (phoneLauncherTap.release(16, 0, 0, 0)) return 146; // duplicate
    if (phoneLauncherTap.overflowCount != 1) return 147;
    for (int source = 0; source < 16; ++source)
        if (phoneLauncherTap.release(source, 0, 0, 0)) return 148;
    phoneLauncherTap.begin(2, 50);
    if (phoneLauncherTap.release(50, 2, 0, 0)) return 149;
    if (phoneLauncherTap.release(17, 0, 0, 0)) return 150;
    phoneLauncherTap.begin(3, 7);
    if (!phoneLauncherTap.release(7, 3, 0, 0)) return 151;

    // Beyond 48 contacts there is no room for another source ID. Keep all
    // phone panel launchers disabled until an explicit cancel/rotation reset;
    // unknown releases must not accidentally clear that safety latch.
    for (int source = 0; source < 49; ++source)
        phoneLauncherTap.begin(source == 0 ? 1 : 0, source);
    // Execute overflow-state checks in Release/NDEBUG too.
    if (phoneLauncherTap.activeCount != 16) return 152;
    if (phoneLauncherTap.overflowCount != 32) return 153;
    if (!phoneLauncherTap.untrackedOverflow) return 154;
    for (int source = 0; source < 49; ++source)
        if (phoneLauncherTap.release(source, 1, 0, 0)) return 155;
    if (!phoneLauncherTap.untrackedOverflow) return 156;
    if (phoneLauncherTap.release(999, 1, 0, 0)) return 157;
    phoneLauncherTap.begin(2, 77);
    if (phoneLauncherTap.release(77, 2, 0, 0)) return 158;
    phoneLauncherTap.invalidate(); // OS cancellation or orientation reset
    if (phoneLauncherTap.untrackedOverflow) return 159;
    phoneLauncherTap.begin(3, 7);
    if (!phoneLauncherTap.release(7, 3, 0, 0)) return 160;

    // Interleaved primary/overflow releases must not lose pointer identity.
    // These state transitions must execute even in Release/NDEBUG builds.
    // Reusing a freed primary slot while overflow fingers remain down must
    // never re-arm a floating-panel launcher.
    for (int source = 0; source < 18; ++source)
        phoneLauncherTap.begin(source == 0 ? 1 : 0, source);
    if (phoneLauncherTap.activeCount != 16) return 161;
    if (phoneLauncherTap.overflowCount != 2) return 162;
    if (phoneLauncherTap.release(3, 1, 0, 0)) return 163;
    phoneLauncherTap.begin(2, 100); // reuse the freed primary slot
    if (phoneLauncherTap.activeCount != 16) return 164;
    if (phoneLauncherTap.overflowCount != 2) return 165;
    if (phoneLauncherTap.release(999, 2, 0, 0)) return 166; // unknown release
    if (phoneLauncherTap.overflowCount != 2) return 167;
    if (phoneLauncherTap.release(17, 2, 0, 0)) return 168;
    if (phoneLauncherTap.overflowCount != 1) return 169;
    if (phoneLauncherTap.release(17, 2, 0, 0)) return 170; // duplicate release
    if (phoneLauncherTap.overflowCount != 1) return 171;
    for (int source = 0; source < 18; ++source)
        if (source != 3 && source != 17)
            if (phoneLauncherTap.release(source, 1, 0, 0)) return 172;
    if (phoneLauncherTap.release(100, 2, 0, 0)) return 173;
    if (phoneLauncherTap.activeCount != 0) return 174;
    if (phoneLauncherTap.overflowCount != 0) return 175;
    phoneLauncherTap.begin(2, 100);
    if (!phoneLauncherTap.release(100, 2, 0, 0)) return 176;

    // A cancelled swipe cannot be re-armed by another finger.
    phoneLauncherTap.begin(1, 7);
    phoneLauncherTap.move(7, 20, 0);
    phoneLauncherTap.begin(2, 8);
    if (phoneLauncherTap.release(7, 1, 0, 0)) return 177;
    if (phoneLauncherTap.release(8, 2, 0, 0)) return 178;


    // Header energy must not overpaint either the original left chrome or
    // the phone toolbar. Desktop/iPad keep the original full-width rendering.
    using DAW::mobile::phoneMixerHeaderEnergyRegion;
    constexpr auto energyPortrait = phoneMixerHeaderEnergyRegion(390, 60, 237, 32);
    static_assert(energyPortrait.x == 60 && energyPortrait.y == 0
                  && energyPortrait.width == 177 && energyPortrait.height == 32);
    constexpr auto energyLandscape = phoneMixerHeaderEnergyRegion(852, 60, 622, 32);
    static_assert(energyLandscape.x == 60 && energyLandscape.width == 562);
    constexpr auto energyNarrow = phoneMixerHeaderEnergyRegion(40, 60, 24, 32);
    static_assert(energyNarrow.x == 40 && energyNarrow.width == 0);
    constexpr auto energyInvalid = phoneMixerHeaderEnergyRegion(-10, 60, 237, -1);
    static_assert(energyInvalid.width == 0 && energyInvalid.height == 0);
    for (int w : {0, 1, 40, 60, 200, 390, 852})
        for (int toolbarStart : {-100, 0, 24, 60, 142, 237, 622, 2000})
        {
            const auto energy = phoneMixerHeaderEnergyRegion(w, 60, toolbarStart, 32);
            // Preserve these Mixer header bounds checks in Release/NDEBUG.
            if (!inside(energy, DAW::mobile::maxInt(0, w), 32))
                return 98;
            if (energy.x < DAW::mobile::minInt(60, w))
                return 99;
            if (static_cast<long long>(energy.x) + energy.width >
                DAW::mobile::maxInt(energy.x, toolbarStart))
                return 100;
        }

    // The toolbar's hover and active glows extend 2 units beyond the
    // painted button. On phones, clip them to the right title-bar zone so
    // neither Mixer strips below y=32 nor the centred title can be painted.
    // This is deliberately phone-only; desktop/iPad keep existing chrome.
    using DAW::mobile::phoneMixerToolbarPaintClip;
    constexpr auto toolbarPaintPortrait = phoneMixerToolbarPaintClip(390, 32, 237);
    static_assert(toolbarPaintPortrait.x == 237 && toolbarPaintPortrait.y == 0
                  && toolbarPaintPortrait.width == 153
                  && toolbarPaintPortrait.height == 32);
    constexpr auto toolbarPaintLandscape = phoneMixerToolbarPaintClip(852, 32, 622);
    static_assert(toolbarPaintLandscape.x == 622
                  && toolbarPaintLandscape.width == 230);
    constexpr auto toolbarPaintTiny = phoneMixerToolbarPaintClip(20, 32, 237);
    static_assert(toolbarPaintTiny.x == 20 && toolbarPaintTiny.width == 0);
    constexpr auto toolbarPaintInvalid = phoneMixerToolbarPaintClip(-1, -1, -100);
    static_assert(toolbarPaintInvalid.x == 0 && toolbarPaintInvalid.width == 0
                  && toolbarPaintInvalid.height == 0);
    for (int w : {-1, 0, 1, 20, 390, 852})
        for (int h : {-1, 0, 1, 32, 44})
            for (int start : {-100, 0, 60, 237, 622, 2000})
            {
                const auto clip = phoneMixerToolbarPaintClip(w, h, start);
                // Keep paint clipping checks active in Release/NDEBUG.
                if (!inside(clip, DAW::mobile::maxInt(0, w),
                                  DAW::mobile::maxInt(0, h)))
                    return 101;
                if (clip.x != DAW::mobile::clampInt(
                        start, 0, DAW::mobile::maxInt(0, w)))
                    return 102;
                if (static_cast<long long>(clip.x) + clip.width
                    != DAW::mobile::maxInt(0, w))
                    return 103;
            }

    // Mixer title-bar phone targets: the desktop 22x20 toolbar was too small.
    // The 32-high title bar caps phone targets at 44x32; fill that height
    // without spilling the pill into Mixer content. Overflow prevents
    // invisible/overlapping actions on narrow phones.
    using DAW::mobile::phoneMixerToolbarLayout;
    using DAW::mobile::phoneMixerBrowser;
    using DAW::mobile::phoneMixerFXChain;
    using DAW::mobile::phoneMixerReset;
    using DAW::mobile::phoneMixerOverflow;
    constexpr auto mixerToolbarPortrait = phoneMixerToolbarLayout(108, 32);
    static_assert(mixerToolbarPortrait.count == 2
                  && mixerToolbarPortrait.buttons[0].action == phoneMixerBrowser
                  && mixerToolbarPortrait.buttons[1].action == phoneMixerOverflow
                  && mixerToolbarPortrait.buttons[0].bounds.width == 44
                  && mixerToolbarPortrait.buttons[0].bounds.height == 32
                  && mixerToolbarPortrait.buttons[0].bounds.y == 0);
    constexpr auto mixerToolbarLandscape = phoneMixerToolbarLayout(144, 32);
    static_assert(mixerToolbarLandscape.count == 3
                  && mixerToolbarLandscape.buttons[0].action == phoneMixerBrowser
                  && mixerToolbarLandscape.buttons[1].action == phoneMixerFXChain
                  && mixerToolbarLandscape.buttons[2].action == phoneMixerReset);
    // A 390-unit portrait window yields ~143 units of right toolbar space.
    // Preserve Browser, FX Chain and Reset instead of needlessly overflowing.
    constexpr auto mixerToolbarNarrowPortrait = phoneMixerToolbarLayout(143, 32);
    static_assert(mixerToolbarNarrowPortrait.count == 3
                  && mixerToolbarNarrowPortrait.buttons[0].action == phoneMixerBrowser
                  && mixerToolbarNarrowPortrait.buttons[1].action == phoneMixerFXChain
                  && mixerToolbarNarrowPortrait.buttons[2].action == phoneMixerReset);
    static_assert(phoneMixerToolbarLayout(142, 32).count == 3);
    static_assert(phoneMixerToolbarLayout(141, 32).count == 2);
    static_assert(phoneMixerToolbarLayout(46, 32).count == 1
                  && phoneMixerToolbarLayout(46, 32).buttons[0].action == phoneMixerOverflow);
    static_assert(phoneMixerToolbarLayout(45, 32).count == 0);
    static_assert(phoneMixerToolbarLayout(108, 20).count == 0);
    static_assert(phoneMixerToolbarLayout(108, 31).count == 0);
    static_assert(phoneMixerToolbarLayout(108, 32).buttons[0].bounds.height == 32);
    // Release/NDEBUG must exercise every Mixer toolbar geometry check.
    for (int w = 0; w <= 500; ++w)
        for (int h : {0, 20, 28, 31, 32, 48})
        {
            const auto layout = phoneMixerToolbarLayout(w, h);
            if (layout.count < 0 || layout.count > 3)
                return 104;
            for (int i = 0; i < layout.count; ++i)
            {
                const auto b = layout.buttons[i];
                if (!inside(b.bounds, w, h))
                    return 105;
                if (b.bounds.width != 44 || b.bounds.height != 32)
                    return 106;
                if (b.bounds.y < 0 || static_cast<long long>(b.bounds.y) + b.bounds.height > h)
                    return 107;
                if (i > 0)
                {
                    const auto previous = layout.buttons[i - 1].bounds;
                    if (static_cast<long long>(previous.x) + previous.width >= b.bounds.x)
                        return 108;
                }
            }
            if (layout.count > 0 && layout.count < 3)
                if (layout.buttons[layout.count - 1].action != phoneMixerOverflow)
                    return 109;
        }

    // A phone Sends window must never cover the APEX header or the bottom
    // Transport, even when opened near the bottom or dragged off-screen.
    constexpr auto sendsPortrait = fitBubblegumSends(393, 852, 360, 800, true, 50, 144);
    static_assert(sendsPortrait.y == 280 && sendsPortrait.height == 420
                  && sendsPortrait.y + sendsPortrait.height <= 852 - 144);
    constexpr auto sendsLandscape = fitBubblegumSends(852, 300, 820, 280, true, 50, 96);
    static_assert(sendsLandscape.y == 58 && sendsLandscape.height == 138
                  && sendsLandscape.y + sendsLandscape.height <= 300 - 96);
    constexpr auto sendsCollapsed = fitBubblegumSends(360, 96, 200, 80, true, 50, 46);
    static_assert(sendsCollapsed.width == 0 && sendsCollapsed.height == 0);
    constexpr auto sendsDesktopUnchanged = fitBubblegumSends(1800, 900, 450, 490, false, 50, 144);
    static_assert(sendsDesktopUnchanged.x == 174 && sendsDesktopUnchanged.y == 130
                  && sendsDesktopUnchanged.width == 260 && sendsDesktopUnchanged.height == 380);
    for (int w : {1, 20, 245, 393, 852})
        for (int h : {1, 96, 220, 300, 852})
            for (int top : {0, 50, 1000})
                for (int bottom : {0, 96, 144, 1000})
                {
                    const auto fitted = fitBubblegumSends(w, h,
                        std::numeric_limits<int>::max(),
                        std::numeric_limits<int>::min(), true, top, bottom);
                    const int safeTop = DAW::mobile::clampInt(top, 0, h);
                    const int safeBottom = DAW::mobile::clampInt(bottom, 0, h - safeTop);
                    // Keep rotation/inset geometry checks active under NDEBUG.
                    if (!inside(fitted, w, h))
                        return 115;
                    if (fitted.height > 0)
                    {
                        if (fitted.y < safeTop)
                            return 116;
                        if (static_cast<long long>(fitted.y) + fitted.height > h - safeBottom)
                            return 117;
                    }
                }

    constexpr auto portrait = fitBubblegumSends(393, 852, 360, 70, true);
    static_assert(portrait.width == 306 && portrait.height == 420
                  && inside(portrait, 393, 852));
    constexpr auto landscape = fitBubblegumSends(852, 300, 820, 60, true);
    static_assert(landscape.width == 306 && landscape.height == 284
                  && inside(landscape, 852, 300));
    constexpr auto tiny = fitBubblegumSends(245, 220, 220, 200, true);
    static_assert(tiny.width == 229 && tiny.height == 204
                  && inside(tiny, 245, 220));
    constexpr auto desktop = fitBubblegumSends(1800, 900, 450, 490, false);
    static_assert(desktop.width == 260 && desktop.height == 380
                  && inside(desktop, 1800, 900));
    // A panel dragged beyond any phone edge must have a valid on-screen
    // recovery position. The UI calls this fitter when the drag ends.
    constexpr auto offLeft = fitBubblegumSends(393, 852, -1000, -1000, true);
    static_assert(offLeft.x == 8 && offLeft.y == 8
                  && inside(offLeft, 393, 852));
    constexpr auto offRight = fitBubblegumSends(393, 852, 20000, 20000, true);
    static_assert(offRight.x == 79 && offRight.y == 424
                  && inside(offRight, 393, 852));
    for (int w : {1, 2, 10, 160, 245, 393, 852})
        for (int h : {1, 2, 10, 120, 220, 300, 852})
            for (int anchor : {-20000, -100, 0, 100, 20000})
            {
                const auto fitted = fitBubblegumSends(w, h, anchor, anchor, true);
                if (!inside(fitted, w, h))
                    return 216;
            }
    // Extreme coordinates from restored windows or drag gesture corruption
    // previously caused signed-int overflow in anchorX - width - 16.
    constexpr int lo = std::numeric_limits<int>::min();
    constexpr int hi = std::numeric_limits<int>::max();
    constexpr auto extremeLeft = fitBubblegumSends(393, 852, lo, lo, true);
    constexpr auto extremeRight = fitBubblegumSends(393, 852, hi, hi, true);
    static_assert(extremeLeft.x == 8 && extremeLeft.y == 8
                  && inside(extremeLeft, 393, 852));
    static_assert(extremeRight.x == 79 && extremeRight.y == 424
                  && inside(extremeRight, 393, 852));
    constexpr auto landscapeExtreme = fitBubblegumSends(852, 300, hi, lo, true);
    static_assert(landscapeExtreme.x == 538 && landscapeExtreme.y == 8
                  && inside(landscapeExtreme, 852, 300));
    constexpr auto desktopExtreme = fitBubblegumSends(1800, 900, lo, hi, false);
    static_assert(desktopExtreme.x == 8 && desktopExtreme.y == 512
                  && inside(desktopExtreme, 1800, 900));
    constexpr auto zero = fitBubblegumSends(0, 0, 0, 0, true);
    static_assert(zero.width == 0 && zero.height == 0);
    for (int w = 1; w <= 900; w += 9)
        for (int h = 1; h <= 900; h += 11)
            for (bool isPhone : {false, true})
            {
                const auto fitted = fitBubblegumSends(w, h, w + 50, -100, isPhone);
                if (!inside(fitted, w, h))
                    return 217;
            }

    // FX browser used a desktop 340x560 rect at x=24 and a top offset
    // derived from desktop Transport. On narrow phones and short landscape
    // windows it could cover the bottom thumb Transport or exit the viewport.
    using DAW::mobile::fitPhonePluginBrowser;
    constexpr auto browserPortrait = fitPhonePluginBrowser(393, 852, 50, 144);
    static_assert(browserPortrait.x == 8 && browserPortrait.y == 58
                  && browserPortrait.width == 340 && browserPortrait.height == 560);
    static_assert(inside(browserPortrait, 393, 852));
    // Maximized phone FX Browser previously escaped the responsive branch:
    // FloatingPanelChrome maximized to the entire parent, covering Transport.
    // Its maximized state must fill only the safe phone workspace.
    constexpr auto browserMaxPortrait = fitPhonePluginBrowser(393, 852, 50, 144, true);
    static_assert(browserMaxPortrait.x == 8 && browserMaxPortrait.y == 58
                  && browserMaxPortrait.width == 377 && browserMaxPortrait.height == 642);
    static_assert(browserMaxPortrait.y + browserMaxPortrait.height <= 852 - 144);
    constexpr auto browserMaxLandscape = fitPhonePluginBrowser(852, 300, 50, 96, true);
    static_assert(browserMaxLandscape.x == 8 && browserMaxLandscape.y == 58
                  && browserMaxLandscape.width == 836 && browserMaxLandscape.height == 138);
    static_assert(browserMaxLandscape.y + browserMaxLandscape.height <= 300 - 96);
    // Dragging the phone FX Browser should not be undone by layout, but
    // releasing it beyond the viewport must keep its title and controls
    // accessible above the persistent bottom Transport.
    using DAW::mobile::fitPhonePluginBrowserPlacement;
    constexpr auto browserDragInside = fitPhonePluginBrowserPlacement(
        393, 852, 50, 144, { 20, 90, 340, 560 });
    static_assert(browserDragInside.x == 20 && browserDragInside.y == 90
                  && browserDragInside.width == 340 && browserDragInside.height == 560);
    constexpr auto browserDragOutside = fitPhonePluginBrowserPlacement(
        393, 852, 50, 144, { 400, 900, 340, 560 });
    static_assert(browserDragOutside.x == 45 && browserDragOutside.y == 140
                  && browserDragOutside.y + browserDragOutside.height <= 852 - 144);
    constexpr auto browserDragNegative = fitPhonePluginBrowserPlacement(
        393, 852, 50, 144, { -500, -500, 340, 560 });
    static_assert(browserDragNegative.x == 8 && browserDragNegative.y == 58);
    constexpr auto browserAfterRotation = fitPhonePluginBrowserPlacement(
        852, 300, 50, 96, browserDragInside);
    static_assert(browserAfterRotation.x == 20 && browserAfterRotation.y == 58
                  && browserAfterRotation.height == 138);
    constexpr auto browserMaxAfterDrag = fitPhonePluginBrowserPlacement(
        852, 300, 50, 96, browserDragOutside, true);
    static_assert(browserMaxAfterDrag.x == 8 && browserMaxAfterDrag.y == 58
                  && browserMaxAfterDrag.width == 836 && browserMaxAfterDrag.height == 138);
    constexpr auto browserFirstOpen = fitPhonePluginBrowserPlacement(
        393, 852, 50, 144, { 0, 0, 0, 0 });
    static_assert(browserFirstOpen.x == browserPortrait.x
                  && browserFirstOpen.y == browserPortrait.y);
    constexpr auto browserNoWorkspace = fitPhonePluginBrowserPlacement(
        360, 96, 50, 46, { 400, 900, 340, 560 });
    static_assert(browserNoWorkspace.width == 0 && browserNoWorkspace.height == 0);
    constexpr auto browserExtremeDrag = fitPhonePluginBrowserPlacement(
        393, 852, 50, 144,
        { std::numeric_limits<int>::max(), std::numeric_limits<int>::min(), 340, 560 });
    static_assert(browserExtremeDrag.x == 45 && browserExtremeDrag.y == 58);
    for (int w : {1, 2, 20, 245, 393, 852})
        for (int h : {1, 50, 96, 300, 852})
        {
            const auto fitted = fitPhonePluginBrowserPlacement(
                w, h, 50, 96, { 100000, -100000, 340, 560 });
            if (!inside(fitted, w, h))
                return 218;
            if (fitted.height > 0)
                if (static_cast<long long>(fitted.y) + fitted.height
                    > h - DAW::mobile::clampInt(96, 0,
                        h - DAW::mobile::clampInt(50, 0, h)))
                    return 219;
        }
    // Browser rows were 22 high and the search field only 22 high. Phones
    // now use 44-unit row hit targets and a 44-unit search input; desktop
    // geometry is unchanged. The 138-high landscape window still shows
    // at least one full row beneath the 28-unit floating chrome.
    using DAW::mobile::pluginBrowserHeaderHeight;
    using DAW::mobile::pluginBrowserSearchSlotHeight;
    using DAW::mobile::pluginBrowserRowHeight;
    static_assert(pluginBrowserRowHeight(true) == 44);
    static_assert(pluginBrowserSearchSlotHeight(true) - 4 == 44);
    static_assert(pluginBrowserHeaderHeight(true) == 0);
    static_assert(pluginBrowserRowHeight(false) == 22);
    static_assert(pluginBrowserSearchSlotHeight(false) == 26);
    static_assert(pluginBrowserHeaderHeight(false) == 28);
    // A swipe over a plugin row must scroll the phone FX Browser, not
    // instantiate an effect on release. Stationary taps still activate.
    using DAW::mobile::pluginBrowserRowTapActivates;
    static_assert(pluginBrowserRowTapActivates(true, 0, 0, true));
    static_assert(pluginBrowserRowTapActivates(true, 8, 0, true));
    static_assert(pluginBrowserRowTapActivates(true, 6, 5, true));
    static_assert(!pluginBrowserRowTapActivates(true, 8, 8, true));
    static_assert(!pluginBrowserRowTapActivates(true, 0, 9, true));
    static_assert(!pluginBrowserRowTapActivates(true, 30, 0, true));
    static_assert(!pluginBrowserRowTapActivates(true, 0, 0, false));
    static_assert(!pluginBrowserRowTapActivates(true,
        std::numeric_limits<int>::min(), std::numeric_limits<int>::max(), true));
    static_assert(pluginBrowserRowTapActivates(false, 30, 0, true));
    static_assert(pluginBrowserRowTapActivates(false, 0, 0, false));
    for (int dx = -12; dx <= 12; ++dx)
        for (int dy = -12; dy <= 12; ++dy)
        {
            const bool expected = dx * dx + dy * dy <= 64;
            // Execute the full swipe/tap grid in Release/NDEBUG as well.
            if (pluginBrowserRowTapActivates(true, dx, dy, true) != expected)
                return 110;
            if (pluginBrowserRowTapActivates(true, dx, dy, false))
                return 111;
        }
    // Regression: swipe far away and return to the original row/control.
    // The final displacement is zero, but the gesture must stay cancelled.
    using DAW::mobile::phoneTapGestureRemainsEligible;
    static_assert(phoneTapGestureRemainsEligible(true, 0, 0));
    static_assert(phoneTapGestureRemainsEligible(true, 8, 0));
    static_assert(!phoneTapGestureRemainsEligible(true, 9, 0));
    static_assert(!phoneTapGestureRemainsEligible(false, 0, 0));
    static_assert(!phoneTapGestureRemainsEligible(true,
        std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
    bool phoneRowTapEligible = true;
    phoneRowTapEligible = phoneTapGestureRemainsEligible(phoneRowTapEligible, 24, 0);
    phoneRowTapEligible = phoneTapGestureRemainsEligible(phoneRowTapEligible, 0, 0);
    if (phoneRowTapEligible) return 201;
    if (pluginBrowserRowTapActivates(true, 0, 0, phoneRowTapEligible)) return 202;
    bool phoneButtonTapEligible = true;
    phoneButtonTapEligible = phoneTapGestureRemainsEligible(phoneButtonTapEligible, 0, 30);
    phoneButtonTapEligible = phoneTapGestureRemainsEligible(phoneButtonTapEligible, 0, 0);
    if (phoneButtonTapEligible) return 203;
    if (phoneButtonTapEligible && DAW::mobile::phoneChromeButtonTapActivates(1, 1, 0, 0)) return 204;
    // A short stationary touch remains eligible.
    bool shortPhoneTap = phoneTapGestureRemainsEligible(true, 4, 3);
    shortPhoneTap = phoneTapGestureRemainsEligible(shortPhoneTap, 0, 0);
    if (!shortPhoneTap) return 205;
    // Phone title-bar buttons must activate on a stationary release over
    // the same control, not on mouseDown or after swiping across controls.
    using DAW::mobile::phoneChromeButtonTapActivates;
    static_assert(phoneChromeButtonTapActivates(1, 1, 0, 0));
    static_assert(phoneChromeButtonTapActivates(2, 2, 8, 0));
    static_assert(!phoneChromeButtonTapActivates(0, 0, 0, 0));
    static_assert(!phoneChromeButtonTapActivates(1, 2, 0, 0));
    static_assert(!phoneChromeButtonTapActivates(3, 0, 0, 0));
    static_assert(!phoneChromeButtonTapActivates(1, 1, 8, 8));
    static_assert(!phoneChromeButtonTapActivates(1, 1, 9, 0));
    static_assert(!phoneChromeButtonTapActivates(1, 1,
        std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
    for (int dx = -12; dx <= 12; ++dx)
        for (int dy = -12; dy <= 12; ++dy)
        {
            const bool tap = dx * dx + dy * dy <= 64;
            if (phoneChromeButtonTapActivates(1, 1, dx, dy) != tap) return 206;
            if (phoneChromeButtonTapActivates(1, 2, dx, dy)) return 207;
        }
    // Regression: a phone rotation during a pressed chrome control must
    // never close/minimize/maximize the newly repositioned floating window.
    using DAW::mobile::PhoneChromeTapState;
    PhoneChromeTapState chromeTap;
    if (chromeTap.release(1, 0, 0)) return 69; // No press.
    chromeTap.begin(1);
    if (!chromeTap.release(1, 0, 0)) return 70; // Stationary close.
    if (chromeTap.release(1, 0, 0)) return 71; // Single activation.
    chromeTap.begin(2);
    chromeTap.move(3, 4);
    if (!chromeTap.release(2, 3, 4)) return 72; // Short movement.
    chromeTap.begin(3);
    chromeTap.move(12, 0);
    chromeTap.move(0, 0);
    if (chromeTap.release(3, 0, 0)) return 73; // Swipe and return.
    chromeTap.begin(1);
    chromeTap.invalidate(); // Parent resized on rotation.
    if (chromeTap.release(1, 0, 0)) return 179;
    chromeTap.begin(3);
    if (chromeTap.release(1, 0, 0)) return 180; // Different button.
    chromeTap.begin(2);
    chromeTap.move(std::numeric_limits<int>::min(),
                   std::numeric_limits<int>::max());
    if (chromeTap.release(2, 0, 0)) return 181; // Extreme drag.
    chromeTap.begin(3);
    if (!chromeTap.release(3, 0, 0)) return 182; // Fresh press after rotation.

    // MixerWindow's phone toolbar uses IDs + 1 (Settings is ID 0), so
    // pressing Settings cannot be confused with an absent touch. All
    // toolbar actions must wait for release; a swipe/rotation cancels them.
    PhoneChromeTapState mixerToolbar;
    if (mixerToolbar.release(1, 0, 0)) return 188;
    mixerToolbar.begin(1); // Settings (toolbar ID 0 + 1).
    if (!mixerToolbar.release(1, 0, 0)) return 189;
    if (mixerToolbar.release(1, 0, 0)) return 190; // Exactly one action.
    mixerToolbar.begin(8); // Overflow.
    if (mixerToolbar.release(7, 0, 0)) return 191; // Different action.
    mixerToolbar.begin(6); // Bubblegum.
    mixerToolbar.move(16, 0);
    mixerToolbar.move(0, 0);
    if (mixerToolbar.release(6, 0, 0)) return 192; // Drag out and back.
    mixerToolbar.begin(2);
    mixerToolbar.invalidate(); // Mixer rotated or resized.
    if (mixerToolbar.release(2, 0, 0)) return 193;
    mixerToolbar.begin(8);
    if (mixerToolbar.release(0, 0, 0)) return 194; // Lift outside.
    mixerToolbar.begin(8);
    mixerToolbar.move(4, 3);
    if (!mixerToolbar.release(8, 4, 3)) return 195; // Legitimate short tap.

    // Left Mixer minimize/maximize use distinct IDs above toolbar IDs.
    // Swipe-out-and-back, releasing over the other button, and rotation
    // must all suppress the action; a stationary release fires once.
    PhoneChromeTapState mixerLeftChrome;
    mixerLeftChrome.begin(101); // Minimize.
    if (mixerLeftChrome.release(102, 0, 0)) return 196; // Released on maximize.
    mixerLeftChrome.begin(102);
    mixerLeftChrome.move(0, 12);
    mixerLeftChrome.move(0, 0);
    if (mixerLeftChrome.release(102, 0, 0)) return 197;
    mixerLeftChrome.begin(101);
    mixerLeftChrome.invalidate(); // Orientation changed.
    if (mixerLeftChrome.release(101, 0, 0)) return 198;
    mixerLeftChrome.begin(102);
    if (!mixerLeftChrome.release(102, 0, 0)) return 199;
    if (mixerLeftChrome.release(102, 0, 0)) return 200;

    // Bubblegum Sends uses this same state for its phone close orb. A
    // scroll/drag that returns to the orb must not close the Sends panel;
    // rotation or safe-inset changes invalidate an outstanding close press.
    PhoneChromeTapState sendsClose;
    sendsClose.begin(1);
    sendsClose.move(0, 9);
    sendsClose.move(0, 0);
    if (sendsClose.release(1, 0, 0))
        return 183;
    sendsClose.begin(1);
    if (sendsClose.release(0, 0, 0)) // Finger lifted outside orb.
        return 184;
    sendsClose.begin(1);
    sendsClose.invalidate(); // Parent resized or safe insets changed.
    if (sendsClose.release(1, 0, 0))
        return 185;
    sendsClose.begin(1);
    sendsClose.move(6, 4);
    if (!sendsClose.release(1, 6, 4)) // Fresh stationary phone tap.
        return 186;
    if (sendsClose.release(1, 0, 0)) // No duplicate close.
        return 187;

    // Phone Transport panel launchers must not open Mixer/Sends/FX/Browser
    // on swipe, on release over a different launcher, or after a drag that
    // returns to its origin. Desktop launchers are intentionally unchanged.
    using DAW::mobile::phoneTransportLauncherTapActivates;
    for (int launcher = 1; launcher <= 4; ++launcher)
    {
        if (!phoneTransportLauncherTapActivates(launcher, launcher, 0, 0)) return 208;
        if (!phoneTransportLauncherTapActivates(launcher, launcher, 6, 5)) return 209;
        if (phoneTransportLauncherTapActivates(launcher, launcher, 9, 0)) return 210;
        if (phoneTransportLauncherTapActivates(launcher, launcher, 8, 8)) return 211;
        if (phoneTransportLauncherTapActivates(launcher, 0, 0, 0)) return 212;
        if (phoneTransportLauncherTapActivates(0, launcher, 0, 0)) return 213;
        if (phoneTransportLauncherTapActivates(launcher, launcher % 4 + 1, 0, 0)) return 214;
        bool eligible = DAW::mobile::phoneTapGestureRemainsEligible(true, 20, 0);
        eligible = DAW::mobile::phoneTapGestureRemainsEligible(eligible, 0, 0);
        if (eligible || (eligible && phoneTransportLauncherTapActivates(
            launcher, launcher, 0, 0))) return 215;
    }
    static_assert(phoneTransportLauncherTapActivates(1, 1, 0, 0));
    static_assert(phoneTransportLauncherTapActivates(4, 4, 8, 0));
    static_assert(!phoneTransportLauncherTapActivates(2, 3, 0, 0));
    static_assert(!phoneTransportLauncherTapActivates(3, 3, 9, 0));
    static_assert(!phoneTransportLauncherTapActivates(4, 4,
        std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
    // Double-tapping a phone title bar must not maximize unexpectedly or
    // overwrite saved floating bounds during the second touch gesture.
    // Desktop title-bar double-click retains its original behavior.
    using DAW::mobile::chromeTitleDoubleClickMaximizes;
    static_assert(!chromeTitleDoubleClickMaximizes(true, false));
    static_assert(!chromeTitleDoubleClickMaximizes(true, true));
    static_assert(chromeTitleDoubleClickMaximizes(false, false));
    static_assert(!chromeTitleDoubleClickMaximizes(false, true));
    for (bool phone : {false, true})
        for (bool overButton : {false, true})
            if (chromeTitleDoubleClickMaximizes(phone, overButton)
                != (!phone && !overButton))
                return 220;
    // Filtering and orientation change can show/hide the vertical scrollbar.
    // Reserve its actual thickness based on row overflow, not stale state.
    using DAW::mobile::pluginBrowserListWidth;
    static_assert(pluginBrowserListWidth(377, 46, 1, 44, 14) == 377);
    static_assert(pluginBrowserListWidth(377, 46, 2, 44, 14) == 363);
    static_assert(pluginBrowserListWidth(377, 44, 1, 44, 14) == 377);
    static_assert(pluginBrowserListWidth(377, 43, 1, 44, 14) == 363);
    static_assert(pluginBrowserListWidth(100, 50, 4, 22, 12) == 88);
    static_assert(pluginBrowserListWidth(100, 50, 0, 44, 12) == 100);
    static_assert(pluginBrowserListWidth(5, 50, 4, 44, 12) == 0);
    static_assert(pluginBrowserListWidth(0, 50, 4, 44, 12) == 0);
    static_assert(pluginBrowserListWidth(100, 0, 4, 44, 12) == 0);
    static_assert(pluginBrowserListWidth(100, 50, 4, 44, -10) == 100);
    for (int width : {0, 1, 5, 100, 377, 852})
        for (int height : {0, 1, 43, 44, 46, 200})
            for (int rows : {0, 1, 2, 50})
            {
                const int listWidth = pluginBrowserListWidth(width, height,
                                                             rows, 44, 14);
                if (listWidth < 0 || listWidth > width)
                    return 221;
                if (width > 0 && height > 0 && rows * 44 <= height)
                    if (listWidth != width)
                        return 222;
            }
    using DAW::mobile::pluginBrowserChromeHeight;
    using DAW::mobile::phoneChromeControlSize;
    static_assert(pluginBrowserChromeHeight(true) == 44);
    static_assert(pluginBrowserChromeHeight(false) == 28);
    static_assert(phoneChromeControlSize(393) == 44);
    static_assert(phoneChromeControlSize(245) == 44);
    static_assert(phoneChromeControlSize(100) == 33);
    static_assert(phoneChromeControlSize(2) == 0);
    static_assert(phoneChromeControlSize(0) == 0);
    for (int w : {0, 1, 2, 10, 100, 245, 393, 852})
    {
        const int side = phoneChromeControlSize(w);
        if (side < 0 || side > 44 || 3 * side > w)
            return 223;
    }
    static_assert(browserMaxLandscape.height - pluginBrowserChromeHeight(true)
                  - pluginBrowserHeaderHeight(true)
                  - pluginBrowserSearchSlotHeight(true) >= pluginBrowserRowHeight(true));
    constexpr auto browserMaxCollapsed = fitPhonePluginBrowser(360, 96, 50, 46, true);
    static_assert(browserMaxCollapsed.width == 0 && browserMaxCollapsed.height == 0);
    constexpr auto browserMaxExtreme = fitPhonePluginBrowser(
        std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), 50, 144, true);
    static_assert(inside(browserMaxExtreme,
                         std::numeric_limits<int>::max(), std::numeric_limits<int>::max()));
    for (int w : {1, 2, 20, 245, 320, 393, 852})
        for (int h : {1, 10, 96, 144, 220, 300, 852})
            for (int top : {0, 50, 1000})
                for (int bottom : {0, 96, 144, 1000})
                {
                    const auto fit = fitPhonePluginBrowser(w, h, top, bottom, true);
                    const int safeTop = DAW::mobile::clampInt(top, 0, h);
                    const int safeBottom = DAW::mobile::clampInt(bottom, 0, h - safeTop);
                    if (!inside(fit, w, h))
                        return 224;
                    if (fit.height > 0)
                    {
                        if (fit.y < safeTop)
                            return 225;
                        if (static_cast<long long>(fit.y) + fit.height > h - safeBottom)
                            return 226;
                    }
                }
    constexpr auto browserNarrow = fitPhonePluginBrowser(320, 640, 50, 144);
    static_assert(browserNarrow.width == 304 && browserNarrow.height == 430
                  && inside(browserNarrow, 320, 640));
    constexpr auto browserLandscape = fitPhonePluginBrowser(852, 300, 50, 96);
    static_assert(browserLandscape.y == 58 && browserLandscape.height == 138
                  && browserLandscape.y + browserLandscape.height <= 300 - 96);
    constexpr auto browserSplit = fitPhonePluginBrowser(245, 220, 50, 96);
    static_assert(browserSplit.width == 229 && browserSplit.height == 58
                  && inside(browserSplit, 245, 220));
    constexpr auto browserCollapsed = fitPhonePluginBrowser(360, 96, 50, 46);
    static_assert(browserCollapsed.width == 0 && browserCollapsed.height == 0);
    constexpr auto browserExtreme = fitPhonePluginBrowser(
        std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), 50, 144);
    static_assert(inside(browserExtreme,
                         std::numeric_limits<int>::max(), std::numeric_limits<int>::max()));
    for (int w : {1, 2, 20, 245, 320, 393, 852})
        for (int h : {1, 10, 96, 144, 220, 300, 852})
            for (int top : {0, 50, 1000})
                for (int bottom : {0, 96, 144, 1000})
                {
                    const auto fit = fitPhonePluginBrowser(w, h, top, bottom);
                    if (fit.width == 0 || fit.height == 0)
                    {
                        if (!(fit.width == 0 && fit.height == 0))
                            return 227;
                        continue;
                    }
                    const int reservedTop = DAW::mobile::clampInt(top, 0, h);
                    const int reservedBottom = DAW::mobile::clampInt(bottom, 0, h - reservedTop);
                    if (!(inside(fit, w, h)))
                        return 228;
                    if (!(fit.y >= reservedTop))
                        return 229;
                    if (!(fit.y + fit.height <= h - reservedBottom))
                        return 230;
                    if (!(fit.width <= 340 && fit.height <= 560))
                        return 231;
                }

    // iPhone previously used desktop's 220-unit Track List at 393 units,
    // leaving too little horizontal Arrangement space. Android already had
    // the compact policy; both phones now share the same bounded calculation.
    using DAW::mobile::phoneTrackListWidth;
    static_assert(phoneTrackListWidth(220, 393, true) == 44);
    static_assert(phoneTrackListWidth(220, 852, true) == 44);
    static_assert(phoneTrackListWidth(220, 20, true) == 19);
    static_assert(phoneTrackListWidth(220, 393) == 108);
    static_assert(phoneTrackListWidth(220, 360) == 108);
    static_assert(phoneTrackListWidth(220, 852) == 213);
    static_assert(phoneTrackListWidth(80, 393) == 80);
    static_assert(phoneTrackListWidth(220, 100) == 99);
    static_assert(phoneTrackListWidth(220, 1) == 0);
    static_assert(phoneTrackListWidth(220, 0) == 0);
    static_assert(phoneTrackListWidth(-1, 393) == 0);
    static_assert(phoneTrackListWidth(220, std::numeric_limits<int>::max()) == 220);
    for (int workspace = 0; workspace <= 900; ++workspace)
    {
        const int width = phoneTrackListWidth(220, workspace);
        if (!(width >= 0 && width <= 220))
            return 232;
        if (!(width < workspace || workspace <= 1))
            return 233;
    }

    // Floating phone Mixer must not cover the persistent bottom Transport,
    // including landscape and when an activity becomes very short.
    using DAW::mobile::fitFloatingMixer;
    constexpr auto mixerPortrait = fitFloatingMixer(393, 852, 52, 144);
    static_assert(inside(mixerPortrait.safe, 393, 852));
    static_assert(inside(mixerPortrait.window, 393, 852));
    static_assert(mixerPortrait.window.y >= mixerPortrait.safe.y);
    static_assert(mixerPortrait.window.y + mixerPortrait.window.height <= 852 - 144);
    static_assert(mixerPortrait.minimumWidth <= mixerPortrait.window.width);
    constexpr auto mixerLandscape = fitFloatingMixer(852, 300, 52, 96);
    static_assert(inside(mixerLandscape.safe, 852, 300));
    static_assert(mixerLandscape.window.y + mixerLandscape.window.height <= 300 - 96);
    static_assert(mixerLandscape.window.height > 0);
    // Quick Send must not force desktop's 260-high Mixer onto a short phone
    // landscape viewport. Desktop/iPad retain their legacy recovery.
    using DAW::mobile::quickSendNeedsDesktopMixerMinimum;
    static_assert(!quickSendNeedsDesktopMixerMinimum(
        true, mixerLandscape.window.height, 260));
    static_assert(!quickSendNeedsDesktopMixerMinimum(true, 0, 260));
    static_assert(quickSendNeedsDesktopMixerMinimum(
        false, mixerLandscape.window.height, 260));
    static_assert(quickSendNeedsDesktopMixerMinimum(false, 259, 260));
    static_assert(!quickSendNeedsDesktopMixerMinimum(false, 260, 260));
    static_assert(!quickSendNeedsDesktopMixerMinimum(false, 340, 260));
    constexpr auto mixerTiny = fitFloatingMixer(360, 96, 50, 46);
    static_assert(mixerTiny.window.width == 0 && mixerTiny.window.height == 0);
    constexpr auto mixerExtreme = fitFloatingMixer(
        std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), 52, 144);
    static_assert(inside(mixerExtreme.safe,
                         std::numeric_limits<int>::max(), std::numeric_limits<int>::max()));
    static_assert(inside(mixerExtreme.window,
                         std::numeric_limits<int>::max(), std::numeric_limits<int>::max()));
    // Drag-release recovery: a mixer entirely inside the safe area is kept;
    // any edge crossing the top header or bottom Transport must be rejected.
    using DAW::mobile::floatingMixerFits;
    using DAW::mobile::PanelBounds;
    static_assert(floatingMixerFits(mixerPortrait, mixerPortrait.window));
    constexpr PanelBounds manuallyPlaced{
        mixerPortrait.safe.x, mixerPortrait.safe.y,
        mixerPortrait.minimumWidth, mixerPortrait.minimumHeight };
    static_assert(floatingMixerFits(mixerPortrait, manuallyPlaced));
    static_assert(!floatingMixerFits(mixerPortrait,
        { manuallyPlaced.x, 0, manuallyPlaced.width, manuallyPlaced.height }));
    static_assert(!floatingMixerFits(mixerPortrait,
        { manuallyPlaced.x, 852 - 144, manuallyPlaced.width, manuallyPlaced.height }));
    static_assert(!floatingMixerFits(mixerPortrait,
        { -500, 80, manuallyPlaced.width, manuallyPlaced.height }));
    static_assert(!floatingMixerFits(mixerPortrait,
        { 390, 80, manuallyPlaced.width, manuallyPlaced.height }));
    static_assert(!floatingMixerFits(mixerPortrait,
        { manuallyPlaced.x, manuallyPlaced.y, 0, manuallyPlaced.height }));
    static_assert(!floatingMixerFits(mixerPortrait,
        { manuallyPlaced.x, manuallyPlaced.y, manuallyPlaced.width - 1, manuallyPlaced.height }));
    static_assert(!floatingMixerFits(mixerPortrait,
        { std::numeric_limits<int>::max(), std::numeric_limits<int>::max(),
          std::numeric_limits<int>::max(), std::numeric_limits<int>::max() }));
    static_assert(!floatingMixerFits(mixerTiny, { 0, 0, 200, 180 }));
    // A phone drag/rotation should clamp only the escaped position, not
    // discard the user's manually selected Mixer width and height.
    using DAW::mobile::constrainFloatingMixerPlacement;
    constexpr PanelBounds movedOffscreen{ -500, 0, 210, 190 };
    constexpr auto recoveredMixer = constrainFloatingMixerPlacement(
        mixerPortrait, movedOffscreen);
    static_assert(recoveredMixer.x == mixerPortrait.safe.x
                  && recoveredMixer.y == mixerPortrait.safe.y
                  && recoveredMixer.width == 210 && recoveredMixer.height == 190);
    static_assert(floatingMixerFits(mixerPortrait, recoveredMixer));
    constexpr auto recoveredFarEdge = constrainFloatingMixerPlacement(
        mixerPortrait, { std::numeric_limits<int>::max(),
                         std::numeric_limits<int>::max(), 210, 190 });
    static_assert(recoveredFarEdge.x + recoveredFarEdge.width
                  == mixerPortrait.safe.x + mixerPortrait.safe.width);
    static_assert(recoveredFarEdge.y + recoveredFarEdge.height
                  == mixerPortrait.safe.y + mixerPortrait.safe.height);
    static_assert(floatingMixerFits(mixerPortrait, recoveredFarEdge));
    constexpr auto unchangedMixer = constrainFloatingMixerPlacement(
        mixerPortrait, manuallyPlaced);
    static_assert(unchangedMixer.x == manuallyPlaced.x
                  && unchangedMixer.y == manuallyPlaced.y
                  && unchangedMixer.width == manuallyPlaced.width
                  && unchangedMixer.height == manuallyPlaced.height);
    constexpr auto oversizedMixer = constrainFloatingMixerPlacement(
        mixerLandscape, mixerPortrait.window);
    static_assert(oversizedMixer.x == mixerLandscape.window.x
                  && oversizedMixer.y == mixerLandscape.window.y
                  && oversizedMixer.width == mixerLandscape.window.width
                  && oversizedMixer.height == mixerLandscape.window.height);
    static_assert(floatingMixerFits(mixerLandscape, oversizedMixer));
    static_assert(constrainFloatingMixerPlacement(
        mixerTiny, { 100, 100, 200, 180 }).width == 0);

    static_assert(floatingMixerFits(mixerLandscape, mixerLandscape.window));
    for (int w : {1, 2, 20, 245, 360, 393, 852})
        for (int h : {1, 10, 96, 144, 220, 300, 852})
            for (int top : {0, 48, 1000})
                for (int bottom : {0, 96, 144, 1000})
                {
                    const auto fit = fitFloatingMixer(w, h, top, bottom);
                    if (fit.safe.width <= 0 || fit.safe.height <= 0)
                    {
                        if (fit.window.width != 0 || fit.window.height != 0)
                            return 201;
                        continue;
                    }
                    if (!inside(fit.safe, w, h)) return 202;
                    if (!inside(fit.window, w, h)) return 203;
                    if (fit.window.x < fit.safe.x || fit.window.y < fit.safe.y) return 204;
                    if (static_cast<long long>(fit.window.x) + fit.window.width > static_cast<long long>(fit.safe.x) + fit.safe.width) return 205;
                    if (static_cast<long long>(fit.window.y) + fit.window.height > static_cast<long long>(fit.safe.y) + fit.safe.height) return 206;
                    if (fit.minimumWidth > fit.window.width) return 207;
                    if (fit.minimumHeight > fit.window.height) return 208;
                    // Arbitrary out-of-bounds restored positions must
                    // recover to a usable window without losing a fitting size.
                    for (int offset : { -1000000, -1, 0, 1000000 })
                    {
                        const auto moved = constrainFloatingMixerPlacement(
                            fit, { offset, -offset, fit.window.width, fit.window.height });
                        if (!floatingMixerFits(fit, moved)) return 209;
                        if (moved.width != fit.window.width
                            || moved.height != fit.window.height) return 210;
                    }
                }
    // Clip Properties contains clip-region FX. A desktop 420x360 dialog
    // overflows a 393-wide phone and covers Transport in short landscape.
    using DAW::mobile::fitPhoneClipProperties;
    using DAW::mobile::phoneClipPropertiesFits;
    constexpr auto clipPortrait = fitPhoneClipProperties(393, 852, 50, 144);
    static_assert(clipPortrait.window.width == 377
                  && clipPortrait.window.height == 360);
    static_assert(clipPortrait.window.y >= 50
                  && clipPortrait.window.y + clipPortrait.window.height <= 852 - 144);
    static_assert(phoneClipPropertiesFits(clipPortrait, clipPortrait.window));
    constexpr auto clipLandscape = fitPhoneClipProperties(852, 300, 50, 96);
    static_assert(clipLandscape.window.width == 420
                  && clipLandscape.window.height == 138);
    static_assert(clipLandscape.window.y >= 50
                  && clipLandscape.window.y + clipLandscape.window.height <= 300 - 96);
    static_assert(phoneClipPropertiesFits(clipLandscape, clipLandscape.window));
    static_assert(!phoneClipPropertiesFits(clipLandscape, clipPortrait.window));
    static_assert(!phoneClipPropertiesFits(clipPortrait,
        { 0, 0, 420, 360 }));
    static_assert(!phoneClipPropertiesFits(clipPortrait,
        { std::numeric_limits<int>::max(), 60, 420, 360 }));
    constexpr auto clipCollapsed = fitPhoneClipProperties(360, 96, 50, 46);
    static_assert(clipCollapsed.window.width == 0
                  && clipCollapsed.window.height == 0);
    constexpr auto clipExtreme = fitPhoneClipProperties(
        std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), 50, 144);
    static_assert(inside(clipExtreme.safe,
        std::numeric_limits<int>::max(), std::numeric_limits<int>::max()));
    static_assert(phoneClipPropertiesFits(clipExtreme, clipExtreme.window));
    for (int w : {1, 2, 20, 245, 360, 393, 852})
        for (int h : {1, 10, 96, 144, 220, 300, 852})
            for (int top : {0, 50, 1000})
                for (int bottom : {0, 96, 144, 1000})
                {
                    const auto fit = fitPhoneClipProperties(w, h, top, bottom);
                    if (fit.safe.width <= 0 || fit.safe.height <= 0)
                    {
                        if (!(fit.window.width == 0 && fit.window.height == 0))
                            return 234;
                        continue;
                    }
                    if (!(inside(fit.safe, w, h)))
                        return 235;
                    if (!(inside(fit.window, w, h)))
                        return 236;
                    if (!(fit.window.y >= fit.safe.y))
                        return 237;
                    if (!(fit.window.y + fit.window.height <= fit.safe.y + fit.safe.height))
                        return 238;
                    if (!(phoneClipPropertiesFits(fit, fit.window)))
                        return 239;
                }

    // A restored FX browser may carry extreme coordinates from a different
    // display. Clamp both edges on rotation without losing its usable size.
    for (int x : { std::numeric_limits<int>::min(), -1000000, 0,
                   1000000, std::numeric_limits<int>::max() })
        for (int y : { std::numeric_limits<int>::min(), -1000000, 0,
                       1000000, std::numeric_limits<int>::max() })
        {
            const auto placed = DAW::mobile::fitPhonePluginBrowserPlacement(
                852, 300, 50, 96, { x, y, 340, 560 });
            // Keep this restored-plugin-browser rotation sweep active with NDEBUG.
            if (placed.width != 340 || placed.height != 138)
                return 65;
            if (placed.x < 0 || placed.y < 50)
                return 66;
            if (static_cast<long long>(placed.x) + placed.width > 852)
                return 67;
            if (static_cast<long long>(placed.y) + placed.height > 204)
                return 68;
        }

    // Cross-panel rotation gauntlet: a portrait FX Browser and Mixer may both
    // remain open when the phone turns landscape. Their *individual* chrome
    // must remain above Transport; overlap between floating panels is allowed.
    constexpr auto browserBeforeRotation = DAW::mobile::fitPhonePluginBrowserPlacement(
        393, 852, 50, 144, { 8, 80, 340, 560 });
    constexpr auto concurrentBrowserAfterRotation = DAW::mobile::fitPhonePluginBrowserPlacement(
        852, 300, 50, 96, browserBeforeRotation);
    static_assert(concurrentBrowserAfterRotation.y >= 50
                  && concurrentBrowserAfterRotation.y + concurrentBrowserAfterRotation.height <= 300 - 96);
    static_assert(concurrentBrowserAfterRotation.width > 0 && concurrentBrowserAfterRotation.height > 0);
    static_assert(!floatingMixerFits(mixerLandscape, mixerPortrait.window));
    static_assert(floatingMixerFits(mixerLandscape, mixerLandscape.window));
    constexpr auto browserAfterReturn = DAW::mobile::fitPhonePluginBrowserPlacement(
        393, 852, 50, 144, concurrentBrowserAfterRotation);
    static_assert(browserAfterReturn.x >= 0 && browserAfterReturn.y >= 50);
    static_assert(browserAfterReturn.y + browserAfterReturn.height <= 852 - 144);

    // The same safe-area contract applies while Sends, FX Browser, Clip FX
    // and the floating Mixer coexist through portrait/landscape transitions.
    for (int w : {245, 393, 852})
        for (int h : {220, 300, 852})
            for (int bottom : {96, 144})
            {
                constexpr int top = 50;
                const auto mixer = fitFloatingMixer(w, h, top, bottom);
                const auto browser = DAW::mobile::fitPhonePluginBrowserPlacement(
                    w, h, top, bottom, { 1000000, -1000000, 340, 560 });
                const auto sends = fitBubblegumSends(
                    w, h, 1000000, -1000000, true, top, bottom);
                const auto clip = fitPhoneClipProperties(w, h, top, bottom);
                // Keep multi-panel rotation checks active in Release/NDEBUG.
                if (browser.x < 0 || browser.y < top)
                    return 52;
                if (static_cast<long long>(browser.y) + browser.height > h - bottom)
                    return 53;
                if (!inside(browser, w, h))
                    return 54;
                if (!inside(sends, w, h))
                    return 55;
                if (!inside(clip.window, w, h))
                    return 56;
                if (sends.height > 0
                    && (sends.y < top
                        || static_cast<long long>(sends.y) + sends.height > h - bottom))
                    return 57;
                if (mixer.safe.width > 0 && mixer.safe.height > 0
                    && !floatingMixerFits(mixer, mixer.window))
                    return 58;
                if (clip.safe.width > 0 && clip.safe.height > 0
                    && !phoneClipPropertiesFits(clip, clip.window))
                    return 59;
            }


    // Release-mode regression: a restored Sends panel must never cover the
    // reserved phone header or bottom Transport after portrait/landscape.
    // Compile-time checks survive NDEBUG (unlike assert()).
    constexpr auto sendsPortraitEdge = fitBubblegumSends(
        393, 852, std::numeric_limits<int>::max(),
        std::numeric_limits<int>::min(), true, 50, 144);
    constexpr auto sendsLandscapeEdge = fitBubblegumSends(
        852, 300, std::numeric_limits<int>::min(),
        std::numeric_limits<int>::max(), true, 50, 96);
    constexpr auto sendsNoWorkspace = fitBubblegumSends(
        393, 144, 100, 100, true, 50, 94);
    static_assert(sendsPortraitEdge.width > 0 && sendsPortraitEdge.height > 0);
    static_assert(sendsPortraitEdge.y >= 50
                  && static_cast<long long>(sendsPortraitEdge.y) + sendsPortraitEdge.height <= 708);
    static_assert(sendsLandscapeEdge.width > 0 && sendsLandscapeEdge.height > 0);
    static_assert(sendsLandscapeEdge.y >= 50
                  && static_cast<long long>(sendsLandscapeEdge.y) + sendsLandscapeEdge.height <= 204);
    static_assert(sendsNoWorkspace.width == 0 && sendsNoWorkspace.height == 0);
    // Phone-only reserved-area policy: desktop/iPad Matrix geometry must
    // ignore phone header/Transport reservations, while phone Sends must
    // collapse rather than overlap them when split-screen leaves no room.
    constexpr auto desktopSendsBaseline = fitBubblegumSends(
        393, 300, 200, 180, false);
    constexpr auto desktopSendsWithPhoneInsets = fitBubblegumSends(
        393, 300, 200, 180, false, 250, 250);
    static_assert(desktopSendsBaseline.x == desktopSendsWithPhoneInsets.x
                  && desktopSendsBaseline.y == desktopSendsWithPhoneInsets.y
                  && desktopSendsBaseline.width == desktopSendsWithPhoneInsets.width
                  && desktopSendsBaseline.height == desktopSendsWithPhoneInsets.height);
    constexpr auto phoneSendsFullyReserved = fitBubblegumSends(
        393, 300, 200, 180, true, 250, 250);
    static_assert(phoneSendsFullyReserved.width == 0
                  && phoneSendsFullyReserved.height == 0);
    constexpr auto phoneSendsNegativeInsets = fitBubblegumSends(
        393, 300, 200, 180, true, -100, -100);
    constexpr auto phoneSendsZeroInsets = fitBubblegumSends(
        393, 300, 200, 180, true, 0, 0);
    static_assert(phoneSendsNegativeInsets.x == phoneSendsZeroInsets.x
                  && phoneSendsNegativeInsets.y == phoneSendsZeroInsets.y
                  && phoneSendsNegativeInsets.width == phoneSendsZeroInsets.width
                  && phoneSendsNegativeInsets.height == phoneSendsZeroInsets.height);

    // Split-window boundary: a single available logical unit must not leak
    // into the reserved header/Transport, and invalid viewports stay empty.
    // Compile-time checks also run when NDEBUG removes runtime assertions.
    constexpr auto sendsOneUnitWorkspace = fitBubblegumSends(
        393, 301, std::numeric_limits<int>::min(),
        std::numeric_limits<int>::max(), true, 150, 150);
    static_assert(sendsOneUnitWorkspace.width == 0
                  && sendsOneUnitWorkspace.height == 0);
    constexpr auto sendsInvalidWidth = fitBubblegumSends(
        -1, 852, 10, 10, true, 50, 144);
    constexpr auto sendsInvalidHeight = fitBubblegumSends(
        393, 0, 10, 10, true, 50, 144);
    static_assert(sendsInvalidWidth.width == 0 && sendsInvalidWidth.height == 0);
    static_assert(sendsInvalidHeight.width == 0 && sendsInvalidHeight.height == 0);

    // Rotation must also clamp the horizontal edge, including restored INT_MIN/MAX
    // positions; vertical-only checks miss off-screen Sends chrome.
    static_assert(sendsPortraitEdge.x >= 0
                  && static_cast<long long>(sendsPortraitEdge.x) + sendsPortraitEdge.width <= 393);
    static_assert(sendsLandscapeEdge.x >= 0
                  && static_cast<long long>(sendsLandscapeEdge.x) + sendsLandscapeEdge.width <= 852);


    // Adversarial FX list boundaries: one pixel of overflow must reserve the
    // scrollbar; exact-fit content must retain the full row hit width.
    // Extreme row counts/thicknesses must not overflow signed arithmetic.
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 131, 3, 44, 12) == 381);
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 132, 3, 44, 12) == 393);
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 133, 3, 44, 12) == 393);
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 1,
        std::numeric_limits<int>::max(), 44, 12) == 381);
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 1, 1, 44,
        std::numeric_limits<int>::max()) == 0);
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 1, -1, 44, 12) == 393);

    // Phone FX swipe-vs-tap boundary: a diagonal drag beyond the circular
    // 8-unit radius must not instantiate a plugin on release. Desktop mouse
    // activation keeps its existing behavior, even outside the row.
    static_assert(DAW::mobile::pluginBrowserRowTapActivates(true, 8, 0, true));
    static_assert(DAW::mobile::pluginBrowserRowTapActivates(true, 0, -8, true));
    static_assert(!DAW::mobile::pluginBrowserRowTapActivates(true, 8, 1, true));
    static_assert(!DAW::mobile::pluginBrowserRowTapActivates(true, 6, 6, true));
    static_assert(!DAW::mobile::pluginBrowserRowTapActivates(true, 0, 0, false));
    static_assert(DAW::mobile::pluginBrowserRowTapActivates(false, 100, 100, false));

    // Circular touch slop must be evaluated as a radius, not an 8x8 box.
    // A diagonal 5x6 gesture is still inside the radius (61 <= 64),
    // whereas 6x6 is outside (72 > 64). Both signs behave symmetrically.
    static_assert(DAW::mobile::pluginBrowserRowTapActivates(true, 5, 6, true));
    static_assert(DAW::mobile::pluginBrowserRowTapActivates(true, -5, -6, true));
    static_assert(!DAW::mobile::pluginBrowserRowTapActivates(true, 6, 6, true));
    static_assert(!DAW::mobile::pluginBrowserRowTapActivates(true, -6, -6, true));
    static_assert(!DAW::mobile::pluginBrowserRowTapActivates(true, 5, 6, false));


    // Phone FX browser: rotation must clamp an off-screen dragged window
    // without placing chrome over the persistent Transport or header.
    // Maximizing intentionally discards the old drag position.
    constexpr auto fxPortraitRestored = DAW::mobile::fitPhonePluginBrowserPlacement(
        393, 852, 50, 144, { 1000000, -1000000, 340, 560 });
    static_assert(fxPortraitRestored.x >= 0 && fxPortraitRestored.y >= 50);
    static_assert(fxPortraitRestored.x + fxPortraitRestored.width <= 393);
    static_assert(fxPortraitRestored.y + fxPortraitRestored.height <= 708);
    constexpr auto fxLandscapeRestored = DAW::mobile::fitPhonePluginBrowserPlacement(
        852, 300, 50, 96, fxPortraitRestored);
    static_assert(fxLandscapeRestored.x >= 0 && fxLandscapeRestored.y >= 50);
    static_assert(fxLandscapeRestored.x + fxLandscapeRestored.width <= 852);
    static_assert(fxLandscapeRestored.y + fxLandscapeRestored.height <= 204);
    constexpr auto fxLandscapeMaximized = DAW::mobile::fitPhonePluginBrowserPlacement(
        852, 300, 50, 96, { 1000000, -1000000, 340, 560 }, true);
    constexpr auto fxLandscapeDefaultMaximized = DAW::mobile::fitPhonePluginBrowser(
        852, 300, 50, 96, true);
    static_assert(fxLandscapeMaximized.x == fxLandscapeDefaultMaximized.x
                  && fxLandscapeMaximized.y == fxLandscapeDefaultMaximized.y
                  && fxLandscapeMaximized.width == fxLandscapeDefaultMaximized.width
                  && fxLandscapeMaximized.height == fxLandscapeDefaultMaximized.height);
    constexpr auto fxNoWorkspace = DAW::mobile::fitPhonePluginBrowserPlacement(
        393, 144, 50, 94, { 1000000, -1000000, 340, 560 });
    static_assert(fxNoWorkspace.width == 0 && fxNoWorkspace.height == 0);

    // Restored FX Browser coordinates may be corrupted at either signed-int
    // extreme. Clamp both axes through rotation without signed overflow or
    // allowing the title bar to cover the persistent phone Transport.
    constexpr auto fxIntMin = DAW::mobile::fitPhonePluginBrowserPlacement(
        393, 852, 50, 144,
        { std::numeric_limits<int>::min(), std::numeric_limits<int>::min(), 340, 560 });
    constexpr auto fxIntMax = DAW::mobile::fitPhonePluginBrowserPlacement(
        852, 300, 50, 96,
        { std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), 340, 560 });
    static_assert(fxIntMin.x >= 0 && fxIntMin.y >= 50);
    static_assert(static_cast<long long>(fxIntMin.x) + fxIntMin.width <= 393
                  && static_cast<long long>(fxIntMin.y) + fxIntMin.height <= 708);
    static_assert(fxIntMax.x >= 0 && fxIntMax.y >= 50);
    static_assert(static_cast<long long>(fxIntMax.x) + fxIntMax.width <= 852
                  && static_cast<long long>(fxIntMax.y) + fxIntMax.height <= 204);

    // FX list scrollbar transition after rotation or search filtering: the
    // final fully visible row must not lose width to a stale scrollbar.
    // Overflow begins only when one additional row exceeds the viewport.
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 132, 3, 44, 12) == 393);
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 132, 4, 44, 12) == 381);
    static_assert(DAW::mobile::pluginBrowserListWidth(852, 88, 2, 44, 12) == 852);
    static_assert(DAW::mobile::pluginBrowserListWidth(852, 88, 3, 44, 12) == 840);
    // A hidden/empty list and desktop-sized rows must not reserve scrollbar
    // space; malformed thickness cannot make a negative-width touch row.
    static_assert(DAW::mobile::pluginBrowserListWidth(100, 44, 0, 44, 12) == 100);
    static_assert(DAW::mobile::pluginBrowserListWidth(100, 44, 2, 44, -10) == 100);
    static_assert(DAW::mobile::pluginBrowserListWidth(100, 44, 2, 44, 200) == 0);
    static_assert(DAW::mobile::pluginBrowserListWidth(0, 44, 2, 44, 12) == 0);
    static_assert(DAW::mobile::pluginBrowserListWidth(100, 0, 2, 44, 12) == 0);

    // Adversarial FX list overflow: the scrollbar decision must avoid
    // multiplying row count by row height (signed overflow at INT_MAX).
    // Exactly fitting rows keep their full hit width; one extra row reserves
    // the scrollbar, including at the largest representable dimensions.
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 132, 3, 44, 12) == 393);
    static_assert(DAW::mobile::pluginBrowserListWidth(393, 131, 3, 44, 12) == 381);
    static_assert(DAW::mobile::pluginBrowserListWidth(
        393, std::numeric_limits<int>::max(),
        std::numeric_limits<int>::max(),
        std::numeric_limits<int>::max(), 12) == 381);
    static_assert(DAW::mobile::pluginBrowserListWidth(
        393, std::numeric_limits<int>::max(), 1,
        std::numeric_limits<int>::max(), 12) == 393);

    // Tiny split-screen / rotated FX Browser: zero-sized workspaces must
    // never produce an interactive off-screen panel or a negative hit area.
    constexpr auto fxOnePixel = DAW::mobile::fitPhonePluginBrowser(1, 1, 0, 0);
    constexpr auto fxTwoPixels = DAW::mobile::fitPhonePluginBrowser(2, 2, 0, 0);
    constexpr auto fxFullyReserved = DAW::mobile::fitPhonePluginBrowser(
        393, 852, 852, 144);
    static_assert(fxOnePixel.width == 1 && fxOnePixel.height == 1);
    static_assert(fxTwoPixels.width == 2 && fxTwoPixels.height == 2);
    static_assert(fxFullyReserved.width == 0 && fxFullyReserved.height == 0);
    constexpr auto fxTinyRestored = DAW::mobile::fitPhonePluginBrowserPlacement(
        2, 2, 0, 0, { std::numeric_limits<int>::max(),
                       std::numeric_limits<int>::min(), 340, 560 });
    static_assert(fxTinyRestored.x == 0 && fxTinyRestored.y == 0);
    static_assert(fxTinyRestored.width == 2 && fxTinyRestored.height == 2);
    // Adversarial portrait/split-screen sweep: every restored FX browser
    // must remain inside the unreserved viewport after an inset change.
    for (int width : { 1, 2, 3, 8, 46, 94, 393, 852 })
        for (int height : { 1, 2, 8, 50, 144, 300, 852 })
            for (int top : { 0, 1, 50, 144 })
                for (int bottom : { 0, 1, 96, 144 })
                {
                    const auto panel = DAW::mobile::fitPhonePluginBrowserPlacement(
                        width, height, top, bottom,
                        { std::numeric_limits<int>::max(),
                          std::numeric_limits<int>::min(), 340, 560 });
                    // Keep the rotation sweep active in Release/NDEBUG CI.
                    if (!inside(panel, width, height))
                        return 40;
                    if (panel.width > 0 && panel.height > 0)
                    {
                        const int safeTop = DAW::mobile::clampInt(top, 0, height);
                        const int safeBottom = DAW::mobile::clampInt(
                            bottom, 0, height - safeTop);
                        if (panel.y < safeTop
                            || static_cast<long long>(panel.y) + panel.height
                                   > height - safeBottom)
                            return 41;
                    }
                }

    // Maximized FX browser must ignore stale restored drag coordinates after
    // portrait/landscape changes, including a fully reserved workspace.
    for (int width : { 1, 393, 852 })
        for (int height : { 1, 300, 852 })
            for (int top : { 0, 50, 852 })
            {
                const auto maximized = DAW::mobile::fitPhonePluginBrowserPlacement(
                    width, height, top, 96,
                    { std::numeric_limits<int>::min(),
                      std::numeric_limits<int>::max(), 340, 560 }, true);
                const auto expected = DAW::mobile::fitPhonePluginBrowser(
                    width, height, top, 96, true);
                // Runtime checks must also execute in Release/NDEBUG CI.
                if (maximized.x != expected.x || maximized.y != expected.y)
                    return 42;
                if (maximized.width != expected.width
                    || maximized.height != expected.height)
                    return 43;
                if (!inside(maximized, width, height))
                    return 44;
            }

    // Three floating-window chrome controls share a narrow phone title bar.
    // Sweep every width around the 132-unit full-size threshold: rounding
    // must never let their combined hit regions exceed the panel.
    for (int width = 0; width <= 200; ++width)
    {
        const int control = DAW::mobile::phoneChromeControlSize(width);
        if (control < 0 || control > 44)
            return 261;
        if (3LL * control > width)
            return 262;
        if (width >= 132 && control != 44)
            return 263;
        if (width < 3 && control != 0)
            return 264;
    }

    // A one-pixel portrait resize must never make floating-window chrome
    // controls shrink or jump backward. This protects drag/close hit regions
    // while Android system insets change incrementally.
    int previousChromeSize = 0;
    for (int width = 0; width <= 200; ++width)
    {
        const int size = DAW::mobile::phoneChromeControlSize(width);
        if (size < previousChromeSize)
            return 265;
        if (width >= 132 && size != previousChromeSize && width > 132)
            return 266;
        previousChromeSize = size;
    }

    // FX row and Transport launcher share the same circular tap threshold.
    // Exhaust the +/-9 boundary after a portrait/landscape transition:
    // diagonal drags outside radius 8 must never activate a plugin.
    for (int dx = -9; dx <= 9; ++dx)
        for (int dy = -9; dy <= 9; ++dy)
        {
            const bool expected = dx * dx + dy * dy <= 64;
            if (DAW::mobile::pluginBrowserRowTapActivates(true, dx, dy, true)
                != expected)
                return 267;
            if (DAW::mobile::phoneTransportLauncherTapActivates(1, 1, dx, dy)
                != expected)
                return 268;
            if (DAW::mobile::pluginBrowserRowTapActivates(true, dx, dy, false))
                return 269;
        }
    // A swipe that leaves the circle and returns to its origin is not a tap.
    // This guards against accidental plugin loading after scrolling.
    for (int dx : { -9, 9 })
        for (int dy : { -9, 9 })
        {
            bool eligible = DAW::mobile::phoneTapGestureRemainsEligible(true, dx, dy);
            eligible = DAW::mobile::phoneTapGestureRemainsEligible(eligible, 0, 0);
            if (eligible)
                return 270;
        }

    // Rotation and split-screen can reduce the floating Mixer's title zone
    // below its 32-unit touch target. Never expose a partially clipped
    // button; once the zone recovers, every action must fit completely.
    for (int zoneWidth : { 0, 45, 46, 93, 94, 141, 142, 393, 852 })
        for (int zoneHeight : { 0, 1, 31, 32, 33, 48, 96 })
        {
            const auto layout = DAW::mobile::phoneMixerToolbarLayout(
                zoneWidth, zoneHeight);
            if ((zoneWidth < 46 || zoneHeight < 32) && layout.count != 0)
                return 248;
            for (int index = 0; index < layout.count; ++index)
            {
                const auto button = layout.buttons[index].bounds;
                if (!inside(button, zoneWidth, zoneHeight))
                    return 249;
                if (button.width != 44 || button.height != 32)
                    return 250;
            }
        }
    // Track-list/Arrangement split during one-unit portrait resizes:
    // reserve a positive timeline whenever the workspace can display both.
    // A restored oversized track width must never consume the Arrangement.
    for (int workspace = 0; workspace <= 512; ++workspace)
        for (int requested : { -1, 0, 1, 108, 256, 512, 1000000 })
        {
            const int track = DAW::mobile::phoneTrackListWidth(requested, workspace);
            if (track < 0 || (track > requested && requested >= 0))
                return 271;
            if (workspace <= 1 || requested <= 0)
            {
                if (track != 0)
                    return 272;
            }
            else if (track >= workspace || track <= 0)
                return 273;
        }
    // Restored track widths must not grow as a narrow split view shrinks.
    for (int requested : { 1, 108, 256, 1000000 })
    {
        int previous = 0;
        for (int workspace = 0; workspace <= 512; ++workspace)
        {
            const int track = DAW::mobile::phoneTrackListWidth(requested, workspace);
            if (track < previous)
                return 274;
            previous = track;
        }
    }

    // A corrupted/restored Track List width can be INT_MAX while Android
    // reports a transient one-unit viewport during rotation. The timeline
    // must remain reachable and the result must never overflow signed int.
    for (int workspace : { -1, 0, 1, 2, 3, 108, 393, 852,
                           std::numeric_limits<int>::max() })
        for (int requested : { std::numeric_limits<int>::min(), -1, 0, 1,
                               108, std::numeric_limits<int>::max() })
        {
            const int track = DAW::mobile::phoneTrackListWidth(requested, workspace);
            if (track < 0 || (requested > 0 && track > requested))
                return 275;
            if (workspace <= 1 || requested <= 0)
            {
                if (track != 0)
                    return 276;
            }
            else if (track <= 0 || track >= workspace)
                return 277;
        }
    // A restored enormous Track List must not hide the timeline on the
    // largest representable viewport (avoid overflowing workspace - track).
    const int hugeWorkspace = std::numeric_limits<int>::max();
    const int hugeTrack = DAW::mobile::phoneTrackListWidth(hugeWorkspace,
                                                            hugeWorkspace);
    if (static_cast<long long>(hugeWorkspace) - hugeTrack < 1)
        return 278;


    // Android can briefly report extreme window bounds during orientation
    // changes. The floating Mixer toolbar must not overflow or create
    // phantom controls when its available zone is malformed.
    for (int zoneWidth : { std::numeric_limits<int>::min(), -1, 0, 1,
                           45, 46, 93, 94, 141, 142,
                           std::numeric_limits<int>::max() })
        for (int zoneHeight : { std::numeric_limits<int>::min(), -1, 0,
                                31, 32, 33, std::numeric_limits<int>::max() })
        {
            const auto layout = DAW::mobile::phoneMixerToolbarLayout(
                zoneWidth, zoneHeight);
            if (layout.count < 0 || layout.count > 4)
                return 279;
            if ((zoneWidth < 46 || zoneHeight < 32) && layout.count != 0)
                return 280;
            for (int index = 0; index < layout.count; ++index)
            {
                const auto bounds = layout.buttons[index].bounds;
                if (!inside(bounds, zoneWidth, zoneHeight))
                    return 281;
                if (bounds.width != 44 || bounds.height != 32)
                    return 282;
            }
        }


    // Restored Track List widths can change one unit at a time while the
    // Arrangement is live. Increasing the requested width must never shrink
    // the visible list, overflow the viewport, or erase the timeline.
    for (int workspace : { 0, 1, 2, 3, 46, 108, 393, 852 })
    {
        int previousTrack = 0;
        for (int requested = 0; requested <= 512; ++requested)
        {
            const int track = DAW::mobile::phoneTrackListWidth(requested, workspace);
            if (track < previousTrack)
                return 287;
            if (track < 0 || track > requested)
                return 288;
            if (workspace > 1 && requested > 0 && track >= workspace)
                return 289;
            previousTrack = track;
        }
    }

    // Rotating a phone must not change Mixer toolbar actions merely because
    // the title region becomes taller. Buttons stay vertically centered and
    // the horizontal hit map remains identical across title heights.
    for (int width : { 0, 45, 46, 93, 94, 141, 142, 393, 852 })
    {
        const auto baseline = DAW::mobile::phoneMixerToolbarLayout(width, 32);
        for (int height : { 32, 33, 47, 48, 96, 852 })
        {
            const auto layout = DAW::mobile::phoneMixerToolbarLayout(width, height);
            if (layout.count != baseline.count)
                return 283;
            for (int index = 0; index < layout.count; ++index)
            {
                const auto bounds = layout.buttons[index].bounds;
                const auto original = baseline.buttons[index];
                if (layout.buttons[index].action != original.action)
                    return 284;
                if (bounds.x != original.bounds.x
                    || bounds.width != original.bounds.width)
                    return 285;
                if (bounds.y != (height - bounds.height) / 2
                    || !inside(bounds, width, height))
                    return 286;
            }
        }
    }

    // FX browser scrollbar: resizing by one logical unit must never
    // increase the usable row width, then decrease it again. The sole
    // transition is from a reserved scrollbar to the full row width.
    // Check exact-fit boundaries and malformed row counts in Release too.
    for (int rows : { -1, 0, 1, 2, 3, 44, 1000000 })
        for (int rowHeight : { -1, 0, 1, 22, 44, 1000000 })
        {
            int previousWidth = 0;
            for (int viewportHeight = 0; viewportHeight <= 256; ++viewportHeight)
            {
                const int usable = DAW::mobile::pluginBrowserListWidth(
                    393, viewportHeight, rows, rowHeight, 12);
                if (usable < 0 || usable > 393)
                    return 290;
                if (viewportHeight > 0 && usable < previousWidth)
                    return 291;
                if (viewportHeight > 0 && rows > 0 && rowHeight > 0)
                {
                    const bool overflow = rows > viewportHeight / rowHeight;
                    if (usable != (overflow ? 381 : 393))
                        return 292;
                }
                previousWidth = usable;
            }
        }

    // FX browser scrollbar geometry must remain bounded when Android
    // supplies malformed dimensions or a corrupted saved scrollbar width.
    // An exact-fit list must not reserve a scrollbar.
    for (int width : { std::numeric_limits<int>::min(), -1, 0, 1,
                       11, 12, 44, 393, std::numeric_limits<int>::max() })
        for (int height : { -1, 0, 1, 43, 44, 45,
                            std::numeric_limits<int>::max() })
            for (int thickness : { std::numeric_limits<int>::min(), -1, 0,
                                   1, 12, 393, std::numeric_limits<int>::max() })
            {
                const int usable = DAW::mobile::pluginBrowserListWidth(
                    width, height, 1, 44, thickness);
                if (usable < 0 || (width >= 0 && usable > width))
                    return 293;
                if (width <= 0 || height <= 0)
                {
                    if (usable != 0)
                        return 294;
                }
                else if (height >= 44 && usable != width)
                    return 295;
                else if (height < 44)
                {
                    const int reserved = thickness <= 0 ? 0
                        : (thickness > width ? width : thickness);
                    if (usable != width - reserved)
                        return 296;
                }
            }

    // A split-screen resize changes the FX browser width independently of
    // its row count. The scrollbar must consume only its fixed thickness,
    // never produce a shrinking hit target as the viewport grows.
    for (int height : { 1, 43, 44, 45, 393 })
    {
        int previous = 0;
        for (int width = 0; width <= 512; ++width)
        {
            const int usable = DAW::mobile::pluginBrowserListWidth(
                width, height, 2, 44, 12);
            if (usable < previous || usable > width)
                return 297;
            const int reserved = height < 88 ? (width < 12 ? width : 12) : 0;
            if (usable != width - reserved)
                return 298;
            previous = usable;
        }
    }


    // FX browser: adding plugin rows cannot increase the touch width.
    // At the exact overflow threshold the scrollbar appears once, and
    // further additions must leave the hit target unchanged.
    for (int width : { 1, 11, 12, 44, 393 })
        for (int height : { 1, 43, 44, 45, 88, 393 })
        {
            int previous = width;
            for (int rows = 0; rows <= 32; ++rows)
            {
                const int usable = DAW::mobile::pluginBrowserListWidth(
                    width, height, rows, 44, 12);
                if (usable < 0 || usable > previous)
                    return 299;
                const bool overflow = rows > height / 44;
                const int reserved = overflow ? (width < 12 ? width : 12) : 0;
                if (usable != width - reserved)
                    return 300;
                previous = usable;
            }
        }


    // FX row-height changes (font scaling and portrait/landscape) must
    // never widen a touch target as rows become taller. Exact fit is not
    // overflow, and malformed nonpositive heights must not reserve space.
    for (int width : { 1, 11, 12, 44, 393 })
        for (int viewport : { 1, 43, 44, 88, 393 })
            for (int rows : { -1, 0, 1, 2, 9, 1000000 })
            {
                int previous = width;
                for (int rowHeight = 0; rowHeight <= 128; ++rowHeight)
                {
                    const int usable = DAW::mobile::pluginBrowserListWidth(
                        width, viewport, rows, rowHeight, 12);
                    if (usable < 0 || usable > width || usable > previous)
                        return 301;
                    const bool overflow = rows > 0 && rowHeight > 0
                        && rows > viewport / rowHeight;
                    const int reserved = overflow ? (width < 12 ? width : 12) : 0;
                    if (usable != width - reserved)
                        return 302;
                    previous = usable;
                }
            }

    // FX Browser placement after phone rotation: corrupted saved origins
    // must be clamped to the safe workspace without changing panel size.
    // A maximized browser must ignore its stale dragged coordinates.
    for (int width : { 1, 2, 44, 320, 393, 852 })
        for (int height : { 1, 44, 128, 480, 852 })
            for (int origin : { std::numeric_limits<int>::min(), -1000,
                                0, 1000, std::numeric_limits<int>::max() })
            {
                const auto expected = DAW::mobile::fitPhonePluginBrowser(
                    width, height, 44, 64);
                const DAW::mobile::PanelBounds restored{
                    origin, origin, 340, 560 };
                const auto fitted = DAW::mobile::fitPhonePluginBrowserPlacement(
                    width, height, 44, 64, restored);
                if (fitted.width != expected.width
                    || fitted.height != expected.height)
                    return 303;
                if (fitted.width > 0 && fitted.height > 0
                    && !inside(fitted, width, height))
                    return 304;
                const auto maximized = DAW::mobile::fitPhonePluginBrowserPlacement(
                    width, height, 44, 64, restored, true);
                const auto maxExpected = DAW::mobile::fitPhonePluginBrowser(
                    width, height, 44, 64, true);
                if (maximized.x != maxExpected.x
                    || maximized.y != maxExpected.y
                    || maximized.width != maxExpected.width
                    || maximized.height != maxExpected.height)
                    return 305;
            }
    // Repeated layout passes after orientation settle must be idempotent.
    for (int width : { 320, 393, 852 })
        for (int height : { 480, 852 })
        {
            const DAW::mobile::PanelBounds stale{ 1000000, -1000000, 340, 560 };
            const auto once = DAW::mobile::fitPhonePluginBrowserPlacement(
                width, height, 44, 64, stale);
            const auto twice = DAW::mobile::fitPhonePluginBrowserPlacement(
                width, height, 44, 64, once);
            if (once.x != twice.x || once.y != twice.y
                || once.width != twice.width || once.height != twice.height)
                return 306;
        }

    // A rotated FX browser must never cover the phone header or persistent
    // Transport. Verify safe-area containment, not merely viewport bounds.
    for (int width : { 1, 44, 320, 393, 852 })
        for (int height : { 1, 44, 128, 480, 852 })
            for (int top : { -1, 0, 44, 1000 })
                for (int bottom : { -1, 0, 64, 1000 })
                {
                    const DAW::mobile::PanelBounds stale{
                        std::numeric_limits<int>::max(),
                        std::numeric_limits<int>::min(), 340, 560 };
                    const auto fitted = DAW::mobile::fitPhonePluginBrowserPlacement(
                        width, height, top, bottom, stale);
                    const int safeTop = DAW::mobile::clampInt(top, 0, height);
                    const int safeBottom = DAW::mobile::clampInt(
                        bottom, 0, height - safeTop);
                    if (fitted.width > 0 && fitted.height > 0)
                    {
                        if (fitted.y < safeTop)
                            return 307;
                        if (static_cast<long long>(fitted.y) + fitted.height
                            > height - safeBottom)
                            return 308;
                        if (!inside(fitted, width, height))
                            return 309;
                    }
                }
    // Restored FX browser dimensions can be zero or corrupt after process
    // recreation. They must fall back to responsive placement, not retain a
    // stale origin; valid sizes should settle after a second layout pass.
    for (int width : { 1, 44, 320, 393, 852 })
        for (int height : { 1, 44, 128, 480, 852 })
            for (int size : { std::numeric_limits<int>::min(), -1, 0,
                              1, 340, std::numeric_limits<int>::max() })
            {
                const DAW::mobile::PanelBounds restored{
                    std::numeric_limits<int>::max(),
                    std::numeric_limits<int>::min(), size, size };
                const auto fitted = DAW::mobile::fitPhonePluginBrowserPlacement(
                    width, height, 44, 64, restored);
                const auto fallback = DAW::mobile::fitPhonePluginBrowser(
                    width, height, 44, 64);
                if (size <= 0 && (fitted.x != fallback.x
                    || fitted.y != fallback.y || fitted.width != fallback.width
                    || fitted.height != fallback.height))
                    return 310;
                if (fitted.width > 0 && fitted.height > 0
                    && !inside(fitted, width, height))
                    return 311;
                const auto settled = DAW::mobile::fitPhonePluginBrowserPlacement(
                    width, height, 44, 64, fitted);
                if (settled.x != fitted.x || settled.y != fitted.y
                    || settled.width != fitted.width
                    || settled.height != fitted.height)
                    return 312;
            }

    // Phone FX browser: safe-area changes from immersive mode or rotation
    // must never leak a maximized panel into the system/Transport regions.
    // Maximization must also be independent of a saved dragged origin.
    for (int width : { 1, 44, 320, 393, 852 })
        for (int height : { 1, 44, 128, 480, 852 })
            for (int top : { 0, 24, 44, 1000 })
                for (int bottom : { 0, 24, 64, 1000 })
                {
                    const DAW::mobile::PanelBounds stale{
                        std::numeric_limits<int>::min(),
                        std::numeric_limits<int>::max(), 1, 1 };
                    const auto maximized = DAW::mobile::fitPhonePluginBrowserPlacement(
                        width, height, top, bottom, stale, true);
                    const auto expected = DAW::mobile::fitPhonePluginBrowser(
                        width, height, top, bottom, true);
                    if (maximized.x != expected.x || maximized.y != expected.y
                        || maximized.width != expected.width
                        || maximized.height != expected.height)
                        return 313;
                    if (maximized.width > 0 && maximized.height > 0)
                    {
                        const int safeTop = DAW::mobile::clampInt(top, 0, height);
                        const int safeBottom = DAW::mobile::clampInt(
                            bottom, 0, height - safeTop);
                        if (!inside(maximized, width, height)
                            || maximized.y < safeTop
                            || static_cast<long long>(maximized.y) + maximized.height
                                > height - safeBottom)
                            return 314;
                    }
                }


    // Phone-only Sends safe-area changes must not alter the desktop/iPad
    // layout. Conversely, phone panels must stay clear of both reservations
    // even if a stale drag anchor lies far outside the rotated viewport.
    for (int width : { 1, 44, 320, 393, 852 })
        for (int height : { 1, 96, 300, 852 })
            for (int anchor : { std::numeric_limits<int>::min(), -1,
                                0, 1000, std::numeric_limits<int>::max() })
        {
            const auto desktop = fitBubblegumSends(
                width, height, anchor, anchor, false);
            for (int top : { -1, 0, 50, 1000 })
                for (int bottom : { -1, 0, 96, 1000 })
                {
                    const auto unchanged = fitBubblegumSends(
                        width, height, anchor, anchor, false, top, bottom);
                    if (unchanged.x != desktop.x || unchanged.y != desktop.y
                        || unchanged.width != desktop.width
                        || unchanged.height != desktop.height)
                        return 315;

                    const auto phone = fitBubblegumSends(
                        width, height, anchor, anchor, true, top, bottom);
                    const int safeTop = DAW::mobile::clampInt(top, 0, height);
                    const int safeBottom = DAW::mobile::clampInt(
                        bottom, 0, height - safeTop);
                    if (phone.width > 0 && phone.height > 0
                        && (!inside(phone, width, height)
                            || phone.y < safeTop
                            || static_cast<long long>(phone.y) + phone.height
                                > height - safeBottom))
                        return 316;
                }
        }


    // Phone Arrangement track-list width must never consume the last timeline
    // unit after a fold/unfold, rotation, or tiny split-screen resize.
    // Desktop/iPad layout does not use this phone-only helper.
    for (int workspace : { std::numeric_limits<int>::min(), -1, 0, 1,
                           2, 44, 108, 320, 393, 852,
                           std::numeric_limits<int>::max() })
        for (int requested : { std::numeric_limits<int>::min(), -1, 0,
                               1, 44, 108, 320, 852,
                               std::numeric_limits<int>::max() })
        {
            const int width = DAW::mobile::phoneTrackListWidth(
                requested, workspace);
            if (width < 0 || width > (requested > 0 ? requested : 0))
                return 317;
            if (workspace <= 1 ? width != 0
                : (width > workspace - 1))
                return 318;
            if (requested > 0 && workspace > 1 && width == 0)
                return 319;
        }

    // Phone Arrangement: expanding the available workspace must never shrink
    // the track-list hit region, nor consume the final timeline unit.
    // Check transitions across the 108-unit minimum and quarter-width rule.
    for (int requested : { 1, 44, 108, 320, 852,
                           std::numeric_limits<int>::max() })
    {
        int previous = 0;
        for (int workspace = 0; workspace <= 2048; ++workspace)
        {
            const int current = DAW::mobile::phoneTrackListWidth(
                requested, workspace);
            if (current < previous)
                return 320;
            if (current < 0 || current > requested
                || (workspace > 1 && current > workspace - 1))
                return 321;
            if (workspace <= 1 && current != 0)
                return 322;
            previous = current;
        }
    }


    // Phone floating Mixer: restored sizes and coordinates can be corrupt
    // after rotation/process recreation. Reject invalid sizes, preserve
    // manually sized valid windows, and stabilize after one layout pass.
    for (int viewportW : { 1, 44, 320, 393, 852 })
        for (int viewportH : { 1, 96, 300, 852 })
            for (int restoredSize : { std::numeric_limits<int>::min(),
                                      -1, 0, 1, 200, 500,
                                      std::numeric_limits<int>::max() })
            {
                const auto fit = DAW::mobile::fitFloatingMixer(
                    viewportW, viewportH, 44, 64);
                const DAW::mobile::PanelBounds stale{
                    std::numeric_limits<int>::max(),
                    std::numeric_limits<int>::min(),
                    restoredSize, restoredSize };
                const auto once = DAW::mobile::constrainFloatingMixerPlacement(
                    fit, stale);
                if (fit.safe.width <= 0 || fit.safe.height <= 0)
                {
                    if (once.width != 0 || once.height != 0)
                        return 323;
                    continue;
                }
                if (!DAW::mobile::floatingMixerFits(fit, once))
                    return 324;
                const bool validSize = restoredSize >= fit.minimumWidth
                    && restoredSize >= fit.minimumHeight
                    && restoredSize <= fit.safe.width
                    && restoredSize <= fit.safe.height;
                if (validSize && (once.width != restoredSize
                    || once.height != restoredSize))
                    return 325;
                const auto twice = DAW::mobile::constrainFloatingMixerPlacement(
                    fit, once);
                if (twice.x != once.x || twice.y != once.y
                    || twice.width != once.width || twice.height != once.height)
                    return 326;
            }

    // Phone Mixer: immersive/fullscreen inset changes and extreme restored
    // drag origins must not place the floating window over header/Transport.
    // Keep these runtime checks active in Release/NDEBUG.
    for (int viewportW : { 1, 44, 320, 393, 852, 2048 })
        for (int viewportH : { 1, 44, 96, 300, 852 })
            for (int top : { -1, 0, 24, 44, 1000,
                             std::numeric_limits<int>::max() })
                for (int bottom : { -1, 0, 24, 64, 1000,
                                    std::numeric_limits<int>::max() })
                {
                    const auto fit = DAW::mobile::fitFloatingMixer(
                        viewportW, viewportH, top, bottom);
                    const auto restored = DAW::mobile::constrainFloatingMixerPlacement(
                        fit, { std::numeric_limits<int>::min(),
                               std::numeric_limits<int>::max(), 200, 180 });
                    if (fit.safe.width <= 0 || fit.safe.height <= 0)
                    {
                        if (restored.width != 0 || restored.height != 0)
                            return 327;
                        continue;
                    }
                    if (!DAW::mobile::floatingMixerFits(fit, restored))
                        return 328;
                    const int safeTop = DAW::mobile::clampInt(top, 0, viewportH);
                    const int safeBottom = DAW::mobile::clampInt(
                        bottom, 0, viewportH - safeTop);
                    if (restored.y < safeTop
                        || static_cast<long long>(restored.y) + restored.height
                            > viewportH - safeBottom)
                        return 329;
                }
    // Phone Quick Send must never restore the desktop 260-high Mixer minimum:
    // that recovery would overlap the persistent Transport in landscape.
    // Conversely, desktop/iPad retain the historical recovery behavior.
    for (int currentHeight : { -1, 0, 1, 64, 179, 180, 259, 260, 261, 852 })
        for (int desktopMinimum : { 0, 1, 180, 260, 1000 })
        {
            if (DAW::mobile::quickSendNeedsDesktopMixerMinimum(
                    true, currentHeight, desktopMinimum))
                return 330;
            if (DAW::mobile::quickSendNeedsDesktopMixerMinimum(
                    false, currentHeight, desktopMinimum)
                != (currentHeight < desktopMinimum))
                return 331;
        }

    // A phone landscape viewport shorter than desktop's 260 minimum must
    // still constrain Quick Send's floating Mixer above its Transport.
    for (int width : { 320, 393, 852, 1280 })
        for (int height : { 96, 180, 220, 259 })
        {
            const auto fit = DAW::mobile::fitFloatingMixer(
                width, height, 44, 64);
            const auto window = DAW::mobile::constrainFloatingMixerPlacement(
                fit, { 0, 0, 800, 260 });
            if (fit.safe.width > 0 && fit.safe.height > 0
                && (!DAW::mobile::floatingMixerFits(fit, window)
                    || window.height > fit.safe.height))
                return 332;
        }


    // Clip FX host: immersive inset changes must keep the opening window
    // inside the usable phone region, even on near-zero split-screen sizes.
    for (int viewportW : { 1, 44, 180, 393, 852 })
        for (int viewportH : { 1, 44, 120, 480, 852 })
            for (int top : { -1, 0, 44, 1000 })
                for (int bottom : { -1, 0, 64, 1000 })
                {
                    const auto fit = DAW::mobile::fitPhoneClipProperties(
                        viewportW, viewportH, top, bottom);
                    if (fit.safe.width <= 0 || fit.safe.height <= 0)
                    {
                        if (fit.window.width != 0 || fit.window.height != 0)
                            return 333;
                        continue;
                    }
                    if (!DAW::mobile::phoneClipPropertiesFits(fit, fit.window))
                        return 334;
                    const int safeTop = DAW::mobile::clampInt(top, 0, viewportH);
                    const int safeBottom = DAW::mobile::clampInt(
                        bottom, 0, viewportH - safeTop);
                    if (fit.window.y < safeTop
                        || static_cast<long long>(fit.window.y) + fit.window.height
                            > viewportH - safeBottom)
                        return 335;
                }

    // Phone FX Browser: a stale drag position after portrait/landscape rotation
    // must be clamped, and a second layout pass must not shift the window.
    // Invalid restored sizes fall back to the same safe default.
    for (int width : { 1, 44, 180, 393, 852 })
        for (int height : { 1, 44, 120, 480, 852 })
            for (int top : { -1, 0, 44, 1000 })
                for (int bottom : { -1, 0, 64, 1000 })
            {
                const auto fitted = DAW::mobile::fitPhonePluginBrowser(
                    width, height, top, bottom);
                const auto once = DAW::mobile::fitPhonePluginBrowserPlacement(
                    width, height, top, bottom,
                    { std::numeric_limits<int>::max(),
                      std::numeric_limits<int>::min(), 340, 560 });
                if (!inside(once, width, height))
                    return 336;
                if (once.width != fitted.width || once.height != fitted.height)
                    return 337;
                const auto twice = DAW::mobile::fitPhonePluginBrowserPlacement(
                    width, height, top, bottom, once);
                if (once.x != twice.x || once.y != twice.y
                    || once.width != twice.width || once.height != twice.height)
                    return 338;
            }
    // A phone Transport gesture interrupted by orientation/fullscreen resize
    // must not open a stale floating Mixer/Sends/FX/Browser launcher. Reset
    // also clears a blocked multi-touch gesture before the next fresh tap.
    for (int launcher : { 1, 2, 3, 4 })
        for (int source : { 0, 7, std::numeric_limits<int>::max() })
        {
            DAW::mobile::PhoneTransportTapState taps;
            taps.begin(launcher, source);
            taps.invalidate(); // parent resized/rotated before mouseUp
            if (taps.release(source, launcher, 0, 0))
                return 339;
            taps.begin(launcher, source);
            taps.begin(launcher, source + (source == std::numeric_limits<int>::max() ? -1 : 1));
            taps.invalidate(); // multi-touch cancellation on recreation
            if (taps.release(source, launcher, 0, 0))
                return 340;
            taps.begin(launcher, source);
            if (!taps.release(source, launcher, 0, 0))
                return 341;
        }

    // Transport launcher must not fire on a release over a different
    // launcher, a foreign touch source, or a drag across the panel row.
    // All four phone launchers share this gesture policy.
    for (int launcher : { 1, 2, 3, 4 })
    {
        const int other = launcher == 4 ? 1 : launcher + 1;
        DAW::mobile::PhoneTransportTapState taps;
        taps.begin(launcher, 7);
        if (taps.release(7, other, 0, 0))
            return 342;
        taps.begin(launcher, 7);
        if (taps.release(8, launcher, 0, 0)
            || taps.release(7, launcher, 0, 0))
            return 343;
        taps.begin(launcher, 7);
        taps.move(7, 1000, 1000);
        if (taps.release(7, launcher, 1000, 1000))
            return 344;
        taps.begin(launcher, 7);
        if (!taps.release(7, launcher, 0, 0))
            return 345;
    }

    // Transport: overflow touch contacts must not re-arm a launcher while
    // any other finger remains down, even beyond the inline 16-source array.
    for (int count : { 2, 16, 17, 32, 48, 49, 64 })
    {
        DAW::mobile::PhoneTransportTapState taps;
        for (int source = 0; source < count; ++source)
            taps.begin(1, source);
        if (taps.release(0, 1, 0, 0))
            return 346;
        for (int source = count - 1; source >= 1; --source)
            if (taps.release(source, 1, 0, 0))
                return 347;
        // Untracked overflow deliberately requires a lifecycle reset.
        taps.invalidate();
        taps.begin(1, 0);
        if (!taps.release(0, 1, 0, 0))
            return 348;
    }


    // Repeated mouseDown from the same JUCE touch source is not a second
    // valid tap; an interrupted gesture cannot reopen Sends or Mixer.
    for (int launcher : { 1, 2, 3, 4 })
    {
        DAW::mobile::PhoneTransportTapState taps;
        taps.begin(launcher, 7);
        taps.begin(launcher, 7);
        if (taps.release(7, launcher, 0, 0))
            return 349;
        taps.begin(launcher, 7);
        if (!taps.release(7, launcher, 0, 0))
            return 350;

        // Once drag exceeds the tap slop, returning to origin must not
        // resurrect the original press after a layout/rotation gesture.
        taps.begin(launcher, 7);
        taps.move(7, 1000, 1000);
        taps.move(7, 0, 0);
        if (taps.release(7, launcher, 0, 0))
            return 351;
    }

    // A foreign touch move during a pending phone launcher tap must cancel
    // the gesture, not let a later release open Mixer/Sends/FX/Browser.
    // A fresh contact must still work after all pending fingers are gone.
    for (int launcher : { 1, 2, 3, 4 })
    {
        DAW::mobile::PhoneTransportTapState taps;
        taps.begin(launcher, 11);
        taps.move(12, 0, 0);
        if (taps.release(11, launcher, 0, 0))
            return 352;
        taps.begin(launcher, 12);
        if (!taps.release(12, launcher, 0, 0))
            return 353;

        // Reusing a touch ID on another launcher before mouseUp must not
        // change the active target or re-arm a cancelled gesture.
        taps.begin(launcher, 11);
        taps.begin(launcher == 4 ? 1 : launcher + 1, 11);
        if (taps.release(11, launcher, 0, 0))
            return 354;
    }

    // Phone launcher hit-slop boundary: movement at exactly eight logical
    // units is a tap; diagonal movement beyond radius eight is a drag.
    // Every launcher uses the same circular threshold, regardless of
    // orientation or the selected floating panel.
    for (int launcher : { 1, 2, 3, 4 })
    {
        for (int source : { 0, 7, 15 })
        {
            DAW::mobile::PhoneTransportTapState taps;
            taps.begin(launcher, source);
            taps.move(source, 8, 0);
            if (!taps.release(source, launcher, 8, 0))
                return 355;

            taps.begin(launcher, source);
            taps.move(source, 7, 5); // sqrt(74) > 8-unit tap radius
            if (taps.release(source, launcher, 0, 0))
                return 356;

            // A cancelled diagonal drag must not poison a fresh tap.
            taps.begin(launcher, source);
            taps.move(source, 0, -8);
            if (!taps.release(source, launcher, 0, -8))
                return 357;
        }
    }

    // Adversarial gesture coordinates: avoid treating an axis-aligned
    // boundary plus one orthogonal unit as an eligible panel launcher tap.
    // Extreme signed displacements must never overflow into a valid tap.
    for (int launcher : { 1, 2, 3, 4 })
    {
        for (int source : { 0, 7, 15 })
        {
            DAW::mobile::PhoneTransportTapState taps;
            taps.begin(launcher, source);
            taps.move(source, 8, 1);
            if (taps.release(source, launcher, 0, 0))
                return 358;

            taps.begin(launcher, source);
            taps.move(source, std::numeric_limits<int>::min(),
                      std::numeric_limits<int>::max());
            if (taps.release(source, launcher, 0, 0))
                return 359;

            // Rotation/recreation must discard a pending press, and a
            // subsequent fresh tap must remain operational.
            taps.begin(launcher, source);
            taps.invalidate();
            if (taps.release(source, launcher, 0, 0))
                return 360;
            taps.begin(launcher, source);
            if (!taps.release(source, launcher, 0, 0))
                return 361;
        }
    }

    // Arrangement: restored scroll offsets and wheel steps may originate
    // from different screen orientations. Clamp using a wide intermediate
    // instead of overflowing when a saved position is near INT_MIN/MAX.
    for (int content : { 0, 1, 320, 2048, std::numeric_limits<int>::max() })
        for (int viewport : { 0, 1, 320, 2048, std::numeric_limits<int>::max() })
            for (int current : { std::numeric_limits<int>::min(), -1, 0, 1,
                                 std::numeric_limits<int>::max() })
                for (int step : { std::numeric_limits<int>::min(), -1, 0, 1,
                                  std::numeric_limits<int>::max() })
                {
                    const int actual = DAW::mobile::timelineWheelClampedPosition(
                        current, content, viewport, step);
                    const long long limit = content > viewport && viewport > 0
                        ? static_cast<long long>(content) - viewport : 0;
                    const long long target = static_cast<long long>(current) + step;
                    const int expected = static_cast<int>(
                        target < 0 ? 0 : target > limit ? limit : target);
                    if (actual != expected)
                        return 362;
                }


    // Maximized phone FX Browser must ignore stale floating coordinates
    // after orientation or immersive-inset changes. Re-layout must remain
    // stable and never restore a desktop-sized window over the Transport.
    for (int width : { 1, 44, 180, 393, 852 })
        for (int height : { 1, 44, 120, 480, 852 })
            for (int top : { -1, 0, 44, 1000 })
                for (int bottom : { -1, 0, 64, 1000 })
                {
                    const auto expected = DAW::mobile::fitPhonePluginBrowser(
                        width, height, top, bottom, true);
                    const auto restored = DAW::mobile::fitPhonePluginBrowserPlacement(
                        width, height, top, bottom,
                        { std::numeric_limits<int>::min(),
                          std::numeric_limits<int>::max(), 340, 560 }, true);
                    if (restored.x != expected.x || restored.y != expected.y
                        || restored.width != expected.width
                        || restored.height != expected.height)
                        return 363;
                    if (!inside(restored, width, height))
                        return 364;
                    const auto again = DAW::mobile::fitPhonePluginBrowserPlacement(
                        width, height, top, bottom, restored, true);
                    if (again.x != restored.x || again.y != restored.y
                        || again.width != restored.width
                        || again.height != restored.height)
                        return 365;
                }


    // Floating (non-maximized) phone FX Browser: a restored desktop
    // position must clamp to the current safe workspace after rotation.
    // Reapplying the same layout must not cause position drift.
    for (int width : { 1, 44, 180, 393, 852 })
        for (int height : { 1, 44, 120, 480, 852 })
            for (int top : { -1, 0, 44, 1000 })
                for (int bottom : { -1, 0, 64, 1000 })
                {
                    const auto fitted = DAW::mobile::fitPhonePluginBrowser(
                        width, height, top, bottom);
                    const auto restored = DAW::mobile::fitPhonePluginBrowserPlacement(
                        width, height, top, bottom,
                        { std::numeric_limits<int>::max(),
                          std::numeric_limits<int>::min(), 340, 560 });
                    if (!inside(restored, width, height))
                        return 366;
                    if (restored.width != fitted.width
                        || restored.height != fitted.height)
                        return 367;
                    const auto again = DAW::mobile::fitPhonePluginBrowserPlacement(
                        width, height, top, bottom, restored);
                    if (again.x != restored.x || again.y != restored.y
                        || again.width != restored.width
                        || again.height != restored.height)
                        return 368;
                }

    // The floating FX Browser must remain below the phone header and
    // above the persistent Transport, not merely inside the viewport.
    // Negative/oversized insets are normalized independently per axis.
    for (int width : { 1, 44, 180, 393, 852 })
        for (int height : { 1, 44, 120, 480, 852 })
            for (int top : { -1, 0, 44, 1000 })
                for (int bottom : { -1, 0, 64, 1000 })
                {
                    const int safeTop = top < 0 ? 0 : top > height ? height : top;
                    const int remaining = height - safeTop;
                    const int safeBottom = bottom < 0 ? 0
                        : bottom > remaining ? remaining : bottom;
                    for (bool maximized : { false, true })
                    {
                        const auto bounds = DAW::mobile::fitPhonePluginBrowserPlacement(
                            width, height, top, bottom,
                            { 999999, -999999, 340, 560 }, maximized);
                        if (bounds.width <= 0 || bounds.height <= 0)
                            continue;
                        if (bounds.y < safeTop
                            || static_cast<long long>(bounds.y) + bounds.height
                                > static_cast<long long>(height) - safeBottom)
                            return 369;
                        if (bounds.x < 0
                            || static_cast<long long>(bounds.x) + bounds.width > width)
                            return 370;
                    }
                }

    // Phone Track List: after orientation or split-view changes, never
    // consume the entire Arrangement width or create a negative pane.
    for (int workspace : { -1, 0, 1, 2, 44, 108, 320, 393, 852,
                           std::numeric_limits<int>::max() })
        for (int requested : { std::numeric_limits<int>::min(), -1, 0, 1,
                               107, 108, 320, 9999,
                               std::numeric_limits<int>::max() })
        {
            const int actual = DAW::mobile::phoneTrackListWidth(
                requested, workspace);
            if (actual < 0 || actual > (requested > 0 ? requested : 0))
                return 371;
            if (workspace <= 1 || requested <= 0)
            {
                if (actual != 0)
                    return 372;
            }
            else if (actual >= workspace || actual > (workspace / 4 > 108
                                                   ? workspace / 4 : 108))
                return 373;
        }

    // Phone Track List regression: growing the requested width cannot
    // shrink the list, and growing the viewport cannot shrink it either.
    // This catches jitter when rotating or restoring an old project width.
    for (int workspace : { 2, 44, 108, 320, 393, 852, 2048 })
    {
        int previous = 0;
        for (int requested = 0; requested <= 2048; ++requested)
        {
            const int actual = DAW::mobile::phoneTrackListWidth(
                requested, workspace);
            if (actual < previous)
                return 374;
            previous = actual;
        }
    }
    for (int requested : { 1, 44, 108, 320, 9999 })
    {
        int previous = 0;
        for (int workspace = 0; workspace <= 2048; ++workspace)
        {
            const int actual = DAW::mobile::phoneTrackListWidth(
                requested, workspace);
            if (actual < previous)
                return 375;
            previous = actual;
        }
    }


    // Arrangement/Transport: playhead runway must be monotonic across
    // transport ticks and never shrink a restored clip/loop extent.
    // Sweep the 2-second boundary and the 24-hour safety limit.
    for (double extent : { 0.0, 1.0, 30.0, 300.0, 86400.0 })
    {
        double previous = -1.0;
        for (int tick = 0; tick <= 86400; tick += 3)
        {
            const double actual = DAW::mobile::timelinePhonePlaybackExtentSeconds(
                extent, static_cast<double>(tick));
            if (!(actual >= extent))
                return 376;
            if (actual < previous)
                return 377;
            previous = actual;
        }
    }
    // Corrupt transport state after project restore must not extend the
    // Arrangement or introduce NaN into viewport geometry. The virtual phone
    // timeline now reserves a 600-second runway even for a short/empty
    // project; the previous 120-second expectation was stale after fixing
    // the 30-second recording-scroll clamp. Long clip/loop extents remain
    // authoritative even if the playhead value was restored incorrectly.
    for (double invalid : { -1.0, 86401.0,
                            std::numeric_limits<double>::infinity(),
                            -std::numeric_limits<double>::infinity(),
                            std::numeric_limits<double>::quiet_NaN() })
    {
        if (DAW::mobile::timelinePhonePlaybackExtentSeconds(120.0, invalid)
            != DAW::mobile::kTimelinePhoneRunwaySeconds)
            return 378;
        if (DAW::mobile::timelinePhonePlaybackExtentSeconds(1200.0, invalid)
            != 1200.0)
            return 379;
    }


    // Floating phone Mixer: after rotation or inset changes, clamp a
    // restored off-screen position without losing a valid manual size.
    // Collapsed/oversized saved windows must use the responsive fallback.
    for (int width : { 1, 44, 180, 393, 852 })
        for (int height : { 1, 44, 120, 480, 852 })
            for (int top : { -1, 0, 52, 1000 })
                for (int bottom : { -1, 0, 96, 1000 })
            {
                const auto fit = DAW::mobile::fitFloatingMixer(
                    width, height, top, bottom);
                for (int x : { std::numeric_limits<int>::min(), -1, 0,
                               std::numeric_limits<int>::max() })
                    for (int y : { std::numeric_limits<int>::min(), -1, 0,
                                   std::numeric_limits<int>::max() })
                        for (int size : { -1, 0, 1, 210, 9999 })
                        {
                            const DAW::mobile::PanelBounds saved{ x, y, size, size };
                            const auto restored =
                                DAW::mobile::constrainFloatingMixerPlacement(fit, saved);
                            if (fit.safe.width > 0 && fit.safe.height > 0
                                && !DAW::mobile::floatingMixerFits(fit, restored))
                                return 382;
                            const auto again =
                                DAW::mobile::constrainFloatingMixerPlacement(fit, restored);
                            if (again.x != restored.x || again.y != restored.y
                                || again.width != restored.width
                                || again.height != restored.height)
                                return 383;
                            if (size >= fit.minimumWidth && size >= fit.minimumHeight
                                && size <= fit.safe.width && size <= fit.safe.height
                                && (restored.width != size || restored.height != size))
                                return 384;
                        }
            }


    // Transport: a cancelled two-finger gesture must never resurrect the
    // original launcher's tap after the second finger leaves. The next
    // independent one-finger tap should work without recreating the view.
    for (int launcher : { 1, 2, 3, 4 })
    {
        DAW::mobile::PhoneTransportTapState taps;
        taps.begin(launcher, 7);
        taps.begin(launcher, 8);
        if (taps.release(8, launcher, 0, 0)
            || taps.release(7, launcher, 0, 0))
            return 385;
        taps.begin(launcher, 7);
        if (!taps.release(7, launcher, 0, 0))
            return 386;

        // A duplicate down for the same source is not a fresh tap.
        taps.begin(launcher, 7);
        taps.begin(launcher, 7);
        if (taps.release(7, launcher, 0, 0))
            return 387;
    }

    // Transport: a 49th simultaneous contact exceeds both tracked arrays.
    // No release may open a panel until an explicit gesture reset after
    // the untracked overflow, including when all known fingers lift.
    for (int launcher : { 1, 2, 3, 4 })
    {
        DAW::mobile::PhoneTransportTapState taps;
        for (int source = 0; source < 49; ++source)
            taps.begin(launcher, source);
        for (int source = 48; source >= 0; --source)
            if (taps.release(source, launcher, 0, 0))
                return 379;
        taps.begin(launcher, 99);
        if (taps.release(99, launcher, 0, 0))
            return 380;
        taps.invalidate(); // orientation/recreation resets overflow latch
        taps.begin(launcher, 99);
        if (!taps.release(99, launcher, 0, 0))
            return 381;
    }

    // Floating Mixer toolbar: narrow phone widths must replace hidden
    // actions with Overflow, never create undersized or overlapping hits.
    // Sweep the exact 46/94/142-unit transitions and rotation-sized zones.
    for (int w = 0; w <= 200; ++w)
        for (int h : { 0, 31, 32, 33, 48, 64 })
        {
            const auto layout = DAW::mobile::phoneMixerToolbarLayout(w, h);
            const int expected = h < 32 || w < 46 ? 0
                               : w < 94 ? 1 : w < 142 ? 2 : 3;
            if (layout.count != expected)
                return 388;
            for (int i = 0; i < layout.count; ++i)
            {
                const auto hit = layout.buttons[i].bounds;
                if (hit.width != 44 || hit.height != 32
                    || hit.x < 0 || hit.y < 0
                    || hit.x + hit.width > w || hit.y + hit.height > h)
                    return 389;
                for (int j = 0; j < i; ++j)
                {
                    const auto other = layout.buttons[j].bounds;
                    if (hit.x < other.x + other.width
                        && other.x < hit.x + hit.width
                        && hit.y < other.y + other.height
                        && other.y < hit.y + hit.height)
                        return 390;
                }
            }
            if (layout.count > 0)
            {
                const auto last = layout.buttons[layout.count - 1].action;
                if (last != (w < 142 ? DAW::mobile::phoneMixerOverflow
                                      : DAW::mobile::phoneMixerReset))
                    return 391;
            }
        }


    // FX Browser after portrait/landscape rotation or search filtering:
    // scrollbar reservation is determined by CURRENT row count, not the
    // previous frame. Exact-fit rows must not steal touch width.
    for (int width : { 0, 1, 8, 44, 180, 393, 852 })
        for (int height : { 0, 1, 44, 88, 352 })
            for (int rowHeight : { 0, 1, 44, 48 })
                for (int rows : { 0, 1, 2, 8, 100 })
                    for (int scrollbar : { 0, 1, 12, 9999 })
                    {
                        const int actual = DAW::mobile::pluginBrowserListWidth(
                            width, height, rows, rowHeight, scrollbar);
                        const bool overflow = width > 0 && height > 0
                            && rows > 0 && rowHeight > 0
                            && rows > height / rowHeight;
                        const int reserved = overflow
                            ? (scrollbar < width ? scrollbar : width) : 0;
                        const int expected = width <= 0 || height <= 0
                            ? 0 : width - reserved;
                        if (actual != expected || actual < 0 || actual > width)
                            return 394;
                    }

    // Floating Mixer toolbar must be deterministic after repeated resize
    // notifications. Height changes must preserve action order and horizontal
    // placement while vertically re-centring targets in the taller title bar.
    // Widths on both sides of each breakpoint are covered.
    for (int width : { 0, 45, 46, 47, 93, 94, 95, 141, 142, 143, 320, 852 })
    {
        const auto baseline = DAW::mobile::phoneMixerToolbarLayout(width, 32);
        for (int height : { 33, 44, 64, 180 })
        {
            const auto resized = DAW::mobile::phoneMixerToolbarLayout(width, height);
            if (resized.count != baseline.count)
                return 392;
            for (int i = 0; i < baseline.count; ++i)
            {
                const auto a = baseline.buttons[i];
                const auto b = resized.buttons[i];
                if (a.action != b.action || a.bounds.x != b.bounds.x
                    || b.bounds.y != (height - 32) / 2
                    || a.bounds.width != b.bounds.width
                    || a.bounds.height != b.bounds.height)
                    return 393;
            }
        }
    }

}

// Cross-device presentation contract: phone-only chrome must never leak into
// the desktop/iPad presentation after an orientation or window-mode change.
// These are compile-time gates so Release builds cannot skip the assertions.
static_assert(!DAW::mobile::timelineViewportChrome(true).showCornerZoom);
static_assert(DAW::mobile::timelineViewportChrome(false).showCornerZoom);
static_assert(!DAW::mobile::desktopRestoreBubbleVisible(true));
static_assert(DAW::mobile::desktopRestoreBubbleVisible(false));

// Portrait Arrangement must remain scrollable even when phone scrollbar
// chrome is hidden. Desktop/iPad must keep the native scrollbar policy.
// Guard all five flags, not only the corner zoom button.
static_assert(!DAW::mobile::timelineViewportChrome(true).showVerticalBar);
static_assert(!DAW::mobile::timelineViewportChrome(true).showHorizontalBar);
static_assert(DAW::mobile::timelineViewportChrome(true).allowVerticalScrollWithoutBar);
static_assert(DAW::mobile::timelineViewportChrome(true).allowHorizontalScrollWithoutBar);
static_assert(DAW::mobile::timelineViewportChrome(false).showVerticalBar);
static_assert(DAW::mobile::timelineViewportChrome(false).showHorizontalBar);
static_assert(!DAW::mobile::timelineViewportChrome(false).allowVerticalScrollWithoutBar);
static_assert(!DAW::mobile::timelineViewportChrome(false).allowHorizontalScrollWithoutBar);

// FX Browser rotation contract: a swipe must never instantiate a plugin,
// even when it ends inside the original row. Desktop clicks remain intact.
static_assert(DAW::mobile::pluginBrowserRowTapActivates(false, 100, 100, false));
static_assert(DAW::mobile::pluginBrowserRowTapActivates(true, 0, 0, true));
static_assert(DAW::mobile::pluginBrowserRowTapActivates(true, 8, 0, true));
static_assert(!DAW::mobile::pluginBrowserRowTapActivates(true, 8, 1, true));
static_assert(!DAW::mobile::pluginBrowserRowTapActivates(true, 0, 0, false));
static_assert(!DAW::mobile::phoneTapGestureRemainsEligible(false, 0, 0));
static_assert(!DAW::mobile::phoneTapGestureRemainsEligible(true, 9, 0));
static_assert(DAW::mobile::phoneTapGestureRemainsEligible(true, 0, 0));

// Narrow portrait Arrangement: Track List must never consume the final
// timeline unit, even when a restored width is larger than the viewport.
// A hidden/zero-width list must not reappear after orientation changes.
static_assert(DAW::mobile::phoneTrackListWidth(500, 1) == 0);
static_assert(DAW::mobile::phoneTrackListWidth(500, 2) == 1);
static_assert(DAW::mobile::phoneTrackListWidth(500, 44) == 43);
static_assert(DAW::mobile::phoneTrackListWidth(500, 393) == 108);
static_assert(DAW::mobile::phoneTrackListWidth(500, 852) == 213);
static_assert(DAW::mobile::phoneTrackListWidth(0, 393) == 0);
static_assert(DAW::mobile::phoneTrackListWidth(-1, 393) == 0);

// Tiny floating panel title bars: close/drag chrome must not demand
// three full 44-unit targets when split-screen width cannot supply them.
static_assert(DAW::mobile::phoneChromeControlSize(0) == 0);
static_assert(DAW::mobile::phoneChromeControlSize(2) == 0);
static_assert(DAW::mobile::phoneChromeControlSize(3) == 1);
static_assert(DAW::mobile::phoneChromeControlSize(131) == 43);
static_assert(DAW::mobile::phoneChromeControlSize(132) == 44);
static_assert(DAW::mobile::phoneChromeControlSize(393) == 44);


// Phone Sends must collapse cleanly when rotation/split-screen leaves no
// vertical space between the APEX header and persistent Transport. A stale
// anchor (including extreme restored coordinates) cannot resurrect a panel.
constexpr bool collapsedSendsRemainBounded = []() constexpr {
    for (int width : { 1, 44, 180, 393, 852 })
        for (int height : { 1, 44, 180, 393, 852 })
            for (int anchor : { std::numeric_limits<int>::min(),
                                std::numeric_limits<int>::max() })
            {
                const auto noRoom = DAW::mobile::fitBubblegumSends(
                    width, height, anchor, anchor, true, height, height);
                if (noRoom.width != 0 || noRoom.height != 0
                    || !inside(noRoom, width, height))
                    return false;
                const auto oneUnit = DAW::mobile::fitBubblegumSends(
                    width, height, anchor, anchor, true, height - 1, 0);
                if (!inside(oneUnit, width, height))
                    return false;
            }
    return true;
}();
static_assert(collapsedSendsRemainBounded);

// Sends panel orientation contract: reserved phone header/Transport space
// must constrain the panel, while desktop/iPad ignore phone-only insets.
constexpr auto sendsPhonePortrait = DAW::mobile::fitBubblegumSends(
    393, 852, 390, 850, true, 64, 88);
constexpr auto sendsPhoneLandscape = DAW::mobile::fitBubblegumSends(
    852, 393, 850, 390, true, 64, 88);
constexpr auto sendsDesktopBaseline = DAW::mobile::fitBubblegumSends(
    852, 393, 850, 390, false);
constexpr auto sendsDesktopWithPhoneInsets = DAW::mobile::fitBubblegumSends(
    852, 393, 850, 390, false, 64, 88);
static_assert(sendsPhonePortrait.y >= 64
              && sendsPhonePortrait.y + sendsPhonePortrait.height <= 852 - 88);
static_assert(sendsPhoneLandscape.y >= 64
              && sendsPhoneLandscape.y + sendsPhoneLandscape.height <= 393 - 88);
static_assert(sendsDesktopBaseline.x == sendsDesktopWithPhoneInsets.x
              && sendsDesktopBaseline.y == sendsDesktopWithPhoneInsets.y
              && sendsDesktopBaseline.width == sendsDesktopWithPhoneInsets.width
              && sendsDesktopBaseline.height == sendsDesktopWithPhoneInsets.height);


// Rotation with corrupt/stale saved insets: clamp both reservations before
// placing Bubblegum Sends, and never let phone-only insets affect desktop/iPad.
// Exercise INT_MIN/MAX as well as exact-fit and collapsed viewport sizes.
constexpr bool sendsExtremeInsetsStaySafe = []() constexpr {
    for (int width : { 1, 2, 44, 393, 852 })
        for (int height : { 1, 2, 44, 393, 852 })
            for (int top : { std::numeric_limits<int>::min(), 0, 64,
                             std::numeric_limits<int>::max() })
                for (int bottom : { std::numeric_limits<int>::min(), 0, 88,
                                    std::numeric_limits<int>::max() })
                {
                    const auto phone = fitBubblegumSends(
                        width, height, std::numeric_limits<int>::max(),
                        std::numeric_limits<int>::min(), true, top, bottom);
                    if (!inside(phone, width, height))
                        return false;
                    const int safeTop = top < 0 ? 0 : top > height ? height : top;
                    const int room = height - safeTop;
                    const int safeBottom = bottom < 0 ? 0
                        : bottom > room ? room : bottom;
                    if (phone.height > 0
                        && (phone.y < safeTop
                            || static_cast<long long>(phone.y) + phone.height
                               > height - safeBottom))
                        return false;
                    const auto desktop = fitBubblegumSends(
                        width, height, 0, 0, false, top, bottom);
                    const auto baseline = fitBubblegumSends(
                        width, height, 0, 0, false);
                    if (desktop.x != baseline.x || desktop.y != baseline.y
                        || desktop.width != baseline.width
                        || desktop.height != baseline.height)
                        return false;
                }
    return true;
}();
static_assert(sendsExtremeInsetsStaySafe);


// Phone floating-panel close orb: preserve a reachable touch rectangle
// after portrait/landscape resize, including near-zero split-screen sizes.
// This only tests the existing portable hit geometry; no DSP/JUCE changes.
constexpr bool phoneCloseTargetsStayInside = []() constexpr {
    for (int width : { 0, 1, 2, 24, 43, 44, 45, 180, 393, 852 })
        for (int height : { 0, 1, 2, 24, 43, 44, 45, 180, 393, 852 })
        {
            const auto hit = DAW::mobile::phoneCloseTouchBounds(width, height);
            if (!inside(hit, width, height))
                return false;
            // A zero-sized axis collapses the whole hit rectangle.
            const int expectedWidth = width == 0 || height == 0
                ? 0 : (width < 44 ? width : 44);
            const int expectedHeight = width == 0 || height == 0
                ? 0 : (height < 44 ? height : 44);
            if (hit.width != expectedWidth || hit.height != expectedHeight)
                return false;
            if (width >= 44 && height >= 44
                && (hit.width < 44 || hit.height < 44))
                return false;
        }
    return true;
}();
static_assert(phoneCloseTargetsStayInside);

// Close orb after phone rotation: the touch target must include the painted
// close centre (25 units from the top/right), even on tiny split-screen panels.
// Negative dimensions must collapse instead of creating an offscreen hit area.
constexpr bool closeOrbCentreRemainsTouchable = []() constexpr {
    for (int width : { -100, -1, 0, 1, 24, 25, 26, 43, 44, 45, 180, 393, 852 })
        for (int height : { -100, -1, 0, 1, 24, 25, 26, 43, 44, 45, 180, 393, 852 })
        {
            const auto hit = phoneCloseTouchBounds(width, height);
            if (width <= 0 || height <= 0)
            {
                if (hit.x != 0 || hit.y != 0 || hit.width != 0 || hit.height != 0)
                    return false;
                continue;
            }
            if (!inside(hit, width, height))
                return false;
            const int centreX = width < 25 ? 0 : width - 25;
            const int centreY = height < 25 ? height : 25;
            // Treat the right/bottom border as part of the hit area.
            if (centreX < hit.x || centreX > hit.x + hit.width
                || centreY < hit.y || centreY > hit.y + hit.height)
                return false;
        }
    return true;
}();
static_assert(closeOrbCentreRemainsTouchable);


// Restored floating panels may carry near-INT_MAX dimensions after a
// display-mode change. The phone close target must not overflow or escape.
constexpr bool closeOrbExtremeDimensionsStayBounded = []() constexpr {
    constexpr int huge = std::numeric_limits<int>::max();
    for (int width : { 1, 25, 44, 393, huge - 1, huge })
        for (int height : { 1, 25, 44, 852, huge - 1, huge })
        {
            const auto hit = phoneCloseTouchBounds(width, height);
            if (!inside(hit, width, height))
                return false;
            if (hit.width != (width < 44 ? width : 44)
                || hit.height != (height < 44 ? height : 44))
                return false;
            if (width >= 44 && height >= 44
                && (hit.width != 44 || hit.height != 44))
                return false;
        }
    return true;
}();
static_assert(closeOrbExtremeDimensionsStayBounded);

// Keep timeline and track-list header reservations identical in both modes.
static_assert(DAW::mobile::arrangementHeaderHeight(false,true) == 64);
static_assert(DAW::mobile::arrangementToolbarHeight(false,true) == 44);
static_assert(DAW::mobile::arrangementRulerHeight(false,true) == 20);
static_assert(DAW::mobile::arrangementToolbarHeight(false) == 48);
static_assert(DAW::mobile::arrangementRulerHeight(false) == 32);
static_assert(DAW::mobile::arrangementHeaderHeight(false) == 80);
static_assert(DAW::mobile::arrangementToolbarHeight(true) == 0);
static_assert(DAW::mobile::arrangementHeaderHeight(true) == 44);
static_assert(DAW::mobile::arrangementHeaderHeight(false) - DAW::mobile::arrangementHeaderHeight(true) == 36);


// Regression: compact portrait removed 36 units from the pinned header.
// Every physical lane, clip and touch coordinate must move together.
constexpr bool premiumLaneAlignmentRegression()
{
    using namespace DAW::mobile;
    for (bool compact : {false, true})
        for (int h : {24, 48, 72, 80, 108, 180, 300})
            for (int expanded : {-1, 0, 1, 4})
                for (int extra : {0, 40, 132, 600})
                {
                    const int origin = arrangementHeaderHeight(compact);
                    if (physicalLaneAtY(origin - 1, h, expanded, extra, origin) != -1)
                        return false;
                    int trackHeaderY = origin;
                    for (int lane = 0; lane < 12; ++lane)
                    {
                        const int y = physicalLaneTop(lane, h, expanded, extra, origin);
                        if (y != trackHeaderY
                            || physicalLaneAtY(y, h, expanded, extra, origin) != lane
                            || physicalLaneAtY(y + h - 1, h, expanded, extra, origin) != lane)
                            return false;
                        // Virtual takes belong to the owning track, never the next one.
                        if (lane == expanded && extra > 0)
                        {
                            if (physicalLaneAtY(y + h, h, expanded, extra, origin) != -1
                                || physicalLaneAtY(y + h + extra - 1, h, expanded, extra, origin) != -1)
                                return false;
                        }
                        trackHeaderY += h + (lane == expanded ? extra : 0);
                    }
                }
    return true;
}
static_assert(premiumLaneAlignmentRegression());
static_assert(DAW::mobile::physicalLaneTop(0, 100, -1, 0, 44) == 44);
static_assert(DAW::mobile::physicalLaneTop(1, 100, -1, 0, 44) == 144);


// Native Tools overlay is bounded by the arranger band, not the full screen.
// It never consumes the clock or the permanent Undo/Redo transport.
constexpr bool premiumToolsPanelSweep()
{
    for (int w : {0,1,12,13,44,220,240,280,320,360,393,852})
        for (int h : {0,1,12,13,44,72,180,320,368,852})
        {
            const auto p = DAW::mobile::premiumPhoneToolsPanel(w,h);
            if (!inside(p,w,h)) return false;
            if (p.width > 360 || p.height > 368) return false;
            if (w > 12 && h > 12)
                if (p.width < 1 || p.height < 1 || p.x < 6 || p.y < 6
                    || p.x + p.width != w - 6 || p.y + p.height > h - 6)
                    return false;
        }
    return true;
}
static_assert(premiumToolsPanelSweep());
static_assert(DAW::mobile::premiumPhoneToolsColumns(279,true) == 3);
static_assert(DAW::mobile::premiumPhoneToolsColumns(280,true) == 4);
static_assert(DAW::mobile::premiumPhoneToolsColumns(393,false) == 2);


// The visual M/S/V controls and their hit rectangles remain identical
// at every LOD boundary, and never occupy the name or waveform area.
constexpr bool clipHeaderTouchTargetsRegression()
{
    using namespace DAW::mobile;
    for (bool phone : {false,true})
        for (bool detail : {false,true})
            for (int w : {0,1,20,33,34,40,41,55,56,69,70,78,79,97,98,99,120,400,4000})
                for (int h : {0,1,8,16,24,35,36,39,40,48,80,240})
                {
                    const auto r=clipHeaderLayout(w,h,phone,detail);
                    if (r.height < 0 || r.height > h || r.buttonCount < 0 || r.buttonCount > 3) return false;
                    if (!detail && r.buttonCount != 0) return false;
                    int lastEnd=0;
                    for (int i=0;i<3;++i)
                    {
                        const auto b=r.button(i);
                        if (!inside(b,w,h)) return false;
                        if (i>=r.buttonCount)
                        {
                            if(b.width || b.height) return false;
                            continue;
                        }
                        if (b.x < lastEnd || b.x+b.width >= r.nameX || b.height != r.height) return false;
                        if (phone && (b.width != 27 || b.height < 20)) return false;
                        lastEnd=b.x+b.width;
                    }
                }
    return true;
}
static_assert(clipHeaderTouchTargetsRegression());
static_assert(DAW::mobile::clipHeaderLayout(99,80,true,true).buttonCount == 3);
static_assert(DAW::mobile::clipHeaderLayout(98,80,true,true).buttonCount == 2);
static_assert(DAW::mobile::clipHeaderLayout(400,80,true,false).buttonCount == 0);


// A hint and an edit must be mutually exclusive. A swipe or a second
// touch invalidates a pending long press, and each hold can fire only once.
constexpr bool toolHintGestureRegression()
{
    using DAW::mobile::ToolHintGesture;
    for (int source : {0,1,5,20})
        for (int dx : {-20,-9,-8,-1,0,1,8,9,20})
            for (int dy : {-20,-9,-8,-1,0,1,8,9,20})
                for (bool longPress : {false,true})
                {
                    ToolHintGesture g;
                    g.begin(source);
                    g.move(source,dx,dy);
                    const bool stationary = dx >= -8 && dx <= 8 && dy >= -8 && dy <= 8;
                    if (longPress)
                    {
                        if (g.hold() != stationary) return false;
                        if (g.hold()) return false;
                    }
                    if (g.release(source) != (stationary && !longPress)) return false;
                    if (g.hold() || g.release(source)) return false;
                    g.begin(source);
                    g.begin(source+1);
                    if (g.hold() || g.release(source)) return false;
                    g.begin(source);
                    g.move(source+1,0,0);
                    if (g.hold() || g.release(source)) return false;
                    g.begin(source);
                    g.reset();
                    if (g.hold() || g.release(source)) return false;
                }
    return true;
}
static_assert(toolHintGestureRegression());


// The UI must not display stale bar 001:1 while audio playback advances.
constexpr bool transportClockRegression()
{
    using DAW::mobile::transportClockReadout;
    for (int rate : {44100,48000,96000,192000})
        for (int n=0; n<256; ++n)
        {
            const std::int64_t boundary = static_cast<std::int64_t>(rate) * n / 2;
            const auto at = transportClockReadout(boundary,rate,120.0);
            if (at.bar != n/4+1 || at.beat != n%4+1 || at.milliseconds != n*500) return false;
            if (n>0)
            {
                const auto before=transportClockReadout(boundary-1,rate,120.0);
                if (before.bar != (n-1)/4+1 || before.beat != (n-1)%4+1) return false;
            }
        }
    const auto seek=transportClockReadout(378288,48000.0,120.0);
    if (seek.bar!=4 || seek.beat!=4 || seek.milliseconds!=7881) return false;
    const auto tempoChanged=transportClockReadout(48000*8,48000,60.0);
    if (tempoChanged.bar!=3 || tempoChanged.beat!=1 || tempoChanged.milliseconds!=8000) return false;
    const auto invalid=transportClockReadout(48000,0,120);
    return invalid.bar==1 && invalid.beat==1 && invalid.milliseconds==0;
}
static_assert(transportClockRegression());


// The touch blade is an explicit confirmation gesture, never a tap-to-cut
// when swipe mode is selected. Horizontal aim does not execute a command.
constexpr bool touchBladeGestureRegression()
{
    using DAW::mobile::TouchBladeGesture;
    for (int source : {0,1,5})
        for (int x : {-100,0,48,200,1024})
            for (int height : {40,90,300,600})
            {
                TouchBladeGesture g;
                // Vertical finger drift must never freeze horizontal positioning.
                g.begin(source,x,100,false,height);
                for(int dy : {-40,0,10,23,24,80})
                {
                    g.move(source,x+50+dy,100+dy);
                    if(g.aimX!=x+50+dy || g.armed) return false;
                }
                if(g.release(source,x+100,100+height)) return false;
                // A separate press on the scissors owns a full-height cut.
                g.begin(source,x,100,true,height);
                g.move(source,x+2,112);
                if(!g.armed || g.aimX!=x) return false;
                g.move(source,x+50,100+height-1);
                if(g.aimX!=x || g.release(source,x+50,100+height-1)) return false;
                g.begin(source,x,100,true,height);
                g.move(source,x,112);
                g.move(source,x+50,100+height);
                if(g.travel!=height || !g.release(source,x+50,100+height)) return false;
                if(g.release(source,x,100+height)) return false;
                // Re-aiming horizontally disarms the handle until the next press.
                g.begin(source,x,100,true,height);
                g.move(source,x+24,102);
                if (g.release(source,x+24,100+height)) return false;
                // Pulling back, cancellation, or a second contact cannot cut.
                g.begin(source,x,100,true,height);
                g.move(source,x,100+height);
                g.move(source,x,105);
                if(g.release(source,x,105)) return false;
                g.begin(source,x,100,true,height);
                g.move(source+1,x,100+height);
                if(g.release(source,x,100+height)) return false;
                g.begin(source,x,100,true,height);
                g.move(source,x,100+height);
                g.cancel();
                if(g.release(source,x,100+height)) return false;
                // Dragging the icon horizontally still positions it.
                g.begin(source,x,100,true,height);
                g.move(source,x+80,115);
                if(g.armed || g.aimX!=x+80) return false;
                if(g.release(source,x+90,115)) return false;
            }
    return true;
}
static_assert(touchBladeGestureRegression());


// Optional routing toolbar: all actions remain reachable, with no undersized
// hit targets or overlap as the floating mixer is resized.
constexpr bool mobileRoutingToolbarAcceptance()
{
    using namespace DAW::mobile;
    for (int w = 0; w <= 1400; ++w)
        for (int h : {0, 31, 32, 44, 60})
        {
            const auto layout = phoneMixerRoutingToolbarLayout(w, h);
            if (w < 46 || h < 32) { if (layout.count != 0) return false; continue; }
            if (layout.count < 1 || layout.count > 4) return false;
            for (int i = 0; i < layout.count; ++i)
            {
                const auto button = layout.buttons[i];
                if (!inside(button.bounds, w, h) || button.bounds.width != 44 || button.bounds.height != 32) return false;
                if (i && layout.buttons[i-1].bounds.x + 48 != button.bounds.x) return false;
            }
            if (layout.count > 1 && layout.buttons[0].action != phoneMixerCables) return false;
            if (layout.count < 4 && layout.buttons[layout.count-1].action != phoneMixerOverflow) return false;
            if (layout.count == 4 && layout.buttons[3].action != phoneMixerReset) return false;
        }
    for (int h = 0; h < 1500; ++h)
    {
        const int lane = phoneMixerRoutingLaneHeight(h);
        if (lane != 0 && (lane < 38 || lane > 72 || h - lane < 116)) return false;
    }
    return true;
}
static_assert(mobileRoutingToolbarAcceptance());
