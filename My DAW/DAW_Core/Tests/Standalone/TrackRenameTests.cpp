// C++17, APEX JUCE module paths. No window or audio device required.
#include "../../Source/UICore/TrackRenameEditor.h"
#include <cstdio>

int main()
{
    using Editor = DAW::TrackRenameEditor;
    unsigned checked = 0;
    for (int w = 64; w <= 700; ++w)
        for (int h = 24; h <= 600; ++h)
        {
            const auto bounds = Editor::boundsFor(w, h);
            const Editor::Rect row(0, 0, w, h);
            const auto local = bounds.withZeroOrigin();
            const auto l = Editor::layoutFor(local);
            const auto usable = [&](Editor::Rect box)
            {
                return !box.isEmpty() && local.contains(box)
                    && (w < 100 || (box.getWidth() >= 20 && box.getHeight() >= 20));
            };

            // Normal rows keep all lower controls accessible. At low zoom
            // the temporary overlay must still remain above playlist takes.
            if (!row.contains(bounds) || bounds.getX() <= 0
                || (h >= 50 && bounds.getBottom() > h / 2)
                || !usable(l.text) || !usable(l.accept) || !usable(l.cancel)
                || l.accept.intersects(l.text) || l.cancel.intersects(l.text)
                || l.accept.getRight() > l.cancel.getX()
                || l.accept.getY() != l.cancel.getY()
                || l.accept.getHeight() != l.cancel.getHeight()
                || std::abs(l.accept.getWidth() - l.cancel.getWidth()) > 1
                || (w < 150 && h >= 96 && l.text.getWidth() != local.getWidth()))
            {
                std::fprintf(stderr, "Invalid track rename layout at %d x %d\n", w, h);
                return 1;
            }
            ++checked;
        }
    std::printf("Track rename geometry passed (%u layouts).\n", checked);
    return 0;
}
