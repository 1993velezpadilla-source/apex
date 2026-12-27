#include "../../Source/PluginHostCore/LiteEditorLayout.h"
#include <cassert>
#include <cstdio>

int main()
{
    using namespace DAW::editorfit;
    int count = 0;
    for (int width = 240; width <= 1536; width += 4)
        for (int height = 216; height <= 1536; height += 4)
        {
            const auto window = liteWindow(width, height, 1000, 602);
            assert(window.w > 0 && window.h > 0 && window.w <= width && window.h <= height);
            const auto c = liteCanvas(window.w - 16, window.h - 16 - 42);
            assert(c.w >= window.w - 16 && c.h >= window.h - 16 - 42);
            assert(c.w >= 320 && c.h >= (c.w >= 580 ? 320 : 560));
            // Bubblegum Delay reserves 52 for the header, 50 for selectors,
            // 11 for gaps and 44 per toggle row, plus a plot on tall screens.
            const bool portrait = c.w < 580;
            const int rows = portrait ? 3 : 2, toggles = portrait ? 2 : 1;
            const int hero = !portrait && c.h < 380 ? 0 :
                5 + std::clamp(c.h - 52 - 50 - rows*82 - toggles*44 - 22, 40, 120);
            const int dial = (c.h - 52 - 50 - 11 - toggles*44 - hero - 6) / rows - 21;
            assert(dial >= 44);
            ++count;
        }
    for (const auto screen : {LiteSize{320, 620}, LiteSize{360, 710}, LiteSize{411, 802},
                              LiteSize{600, 900}, LiteSize{853, 1195}})
        for (const auto portrait : {false, true})
        {
            const auto w = portrait ? screen.w : screen.h;
            const auto h = portrait ? screen.h : screen.w;
            const auto opto = liteOptoFace(w, h);
            const auto bounds = liteWindow(w, h, opto.w, opto.h + 42);
            const auto canvas = liteCanvas(bounds.w - 16, bounds.h - 58);
            assert((canvas.h > canvas.w * 1.10f) == portrait);
            if (portrait) assert(bounds.h >= 550);
        }
    for (int i = 0; i < 600; ++i)
    {
        const auto p = liteWindow(360,710,1000,602);
        const auto l = liteWindow(710,360,1000,602);
        assert(p.w == 324 && p.h == 602 && l.w == 639 && l.h == 324);
        const auto editor = liteCanvas(l.w - 16, l.h - 58);
        assert(editor.w >= 610 && editor.h >= 320);
    }
    std::printf("PASS %d workspace sizes and 600 portrait/landscape cycles\n", count);
}
