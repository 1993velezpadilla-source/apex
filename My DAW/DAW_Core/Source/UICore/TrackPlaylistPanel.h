#pragma once
#include <JuceHeader.h>
#if JUCE_ANDROID
 #include "../DeviceCore/AndroidJni.h"
#endif
#include "ApexRadialContextMenu.h"
#include "ApexPointerPolicy.h"
#include "QuickSwipeGesture.h"
#include "TouchGlide.h"
#include "TrackPlaylistInlineLayoutCore.h"
#include "PlaylistWaveformGeometryCore.h"
#include "../SoundEngineCore/ApexSourceReadContractCore.h"
#include <map>
#include <set>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include "../TrackCore/TrackPlaylistCompCore.h"
#include "../CommandCore/CommandManager.h"

namespace DAW
{
// APEX Playlist View: one selected track, expandable take lanes underneath the
// active main/target strip. Selection drag + arrow promotes by sample location.
// Docked beneath the native arranger, with the same project-sample timeline.
// A dedicated take workspace preserves existing track-drag/layout authority
// until true per-track expandable lanes are implemented in ArrangementCore.
class TrackPlaylistPanel final : public juce::Component
{
public:
    TrackPlaylistPanel(TrackManager& tracks, ClipManager& clips,
                       AudioFileManager& audioFiles)
        : tracks_(tracks), clips_(clips), audioFiles_(audioFiles)
    {
        setOpaque(true);
        setWantsKeyboardFocus(true);
        addAndMakeVisible(newButton_);
        addAndMakeVisible(duplicateButton_);
        addAndMakeVisible(closeButton_);
        addChildComponent(renameEditor_);
        renameEditor_.setSelectAllWhenFocused(true);
        renameEditor_.onReturnKey = [this] { commitRename(); };
        renameEditor_.onEscapeKey = [this] { renamePlaylistId_.clear(); renameEditor_.setVisible(false); };
        renameEditor_.onFocusLost = [this] { commitRename(); };
        newButton_.setButtonText("+ New Playlist");
        duplicateButton_.setButtonText("Duplicate Main");
        closeButton_.setButtonText("Close");
        newButton_.onClick = [this] { createNew(false); };
        duplicateButton_.onClick = [this] { createNew(true); };
        closeButton_.onClick = [this] { if (onClose) onClose(); };
    }

    void setInlineMode(bool inlineMode)
    {
        if (inlineMode_ == inlineMode) return;
        glide_.stop();
        // A pending radial action belongs to the old lane layout.
        touchTap_.cancel();
        ++contextGeneration_;
        renamePlaylistId_.clear();
        renameEditor_.setVisible(false);
        if (selectionDragging_)
        {
            selectionDragging_ = false;
            selectionStart_ = selectionEnd_ = -1;
        }
        inlineMode_ = inlineMode;
        if (auto* track = tracks_.getTrack(trackId_))
        {
            batch_.prune(eligibleBatchLanes(*track));
            if (!visiblePlaylistIds(*track).contains(selectedPlaylist_))
            {
                selectedPlaylist_.clear();
                selectionStart_ = selectionEnd_ = -1;
            }
        }
        else
        {
            batch_.clear();
            selectedPlaylist_.clear();
            selectionStart_ = selectionEnd_ = -1;
        }
        newButton_.setVisible(!inlineMode_);
        duplicateButton_.setVisible(!inlineMode_);
        closeButton_.setVisible(!inlineMode_);
        scrollY_ = 0;
        if (onSelectionChanged) onSelectionChanged();
        repaint();
    }

    void visibilityChanged() override
    {
        if (isVisible()) return;
        swipe_.cancel();
        quickSwipe_ = false;
        glide_.stop();
        touchTap_.cancel();
        ++contextGeneration_;
        renamePlaylistId_.clear();
        renameEditor_.setVisible(false);
        selectionDragging_ = false;
        selectionStart_ = selectionEnd_ = -1;
        selectedPlaylist_.clear();
        batch_.clear();
    }

    void setInlineTakeHeight(int pixels)
    {
        const int height = juce::jlimit(TrackPlaylistInlineLayoutCore::minTakeHeight,
                                       TrackPlaylistInlineLayoutCore::maxTakeHeight, pixels);
        if (inlineTakeHeight_ == height) return;
        inlineTakeHeight_ = height;
        touchTap_.cancel();
        if(selectionDragging_) { selectionDragging_=false; selectionStart_=selectionEnd_=-1; if(onSelectionChanged) onSelectionChanged(); }
        repaint();
    }

    void createForTrack(const TrackID& id, bool duplicate, double engineRate)
    {
        showForTrack(id, engineRate);
        createNew(duplicate);
    }

    std::function<bool()> canModify;
    std::function<bool()> canEditStructure;
    std::function<void(const juce::String&)> onError;
    std::function<void(int,int)> onRevealTake;
    std::function<void()> onChanged;
    std::function<void()> onClose;
    std::function<void(bool)> onTimelineZoom;
    std::function<void(float)> onTimelinePan;
    std::function<void(float)> onTimelineVerticalScroll;
    std::function<juce::Point<int>()> getTimelineScrollLimits; // position, maximum
    std::function<void()> onSelectionChanged;
    std::function<bool(const TrackID&,const juce::StringArray&,const juce::String&)> onEditChecked;
    std::function<bool(const TrackID&,const juce::String&)> onCreateChecked;
    std::function<bool(const TrackID&,const juce::String&,const juce::String&,int64_t,int64_t)> onPromoteChecked;
    std::function<bool(const TrackID&,const juce::String&,const juce::String&,int64_t,int64_t)> onMoveChecked;
    std::function<bool(const TrackID&,const juce::String&,int64_t)> onSplitChecked;
    std::function<bool(const TrackID&,const juce::String&,int64_t,int64_t)> onTrimChecked;
    std::function<bool(const TrackID&,const juce::String&,const ClipID&,int64_t,int64_t)> onTimelineMoveChecked;
    std::function<int64_t(int64_t,int64_t)> onSnapTimelineMove;
    std::function<bool(const TrackID&,const juce::String&,const juce::String&,const ClipID&,int64_t,int64_t)> onCrossLaneMoveChecked;
    std::function<bool(const TrackID&,const juce::String&,const juce::String&,int64_t,int64_t,bool,bool)> onTransferToNewChecked;

    // Clicking the always-visible arrow in the owning TrackList header must
    // promote only a real phrase selection from THAT take, never stale ranges
    // belonging to a different playlist.
    const TrackID& getCurrentTrackID() const noexcept { return trackId_; }

    bool hasPhraseForLane(const TrackID& id, const juce::String& laneId) const
    {
        if ((canModify && !canModify()) || (canEditStructure && !canEditStructure())
            || selectionDragging_ || batch_.mode || !batch_.ids.isEmpty() || trackId_ != id || laneId.isEmpty() || selectedPlaylist_ != laneId
            || selectionStart_ < 0 || selectionEnd_ <= selectionStart_)
            return false;
        auto* track = tracks_.getTrack(trackId_);
        if (!track) return false;
        return visiblePlaylistIds(*track).contains(laneId);
    }

    bool canPromoteForLane(const TrackID& id,const juce::String& lane) const
    {
        auto* track=tracks_.getTrack(id);
        return track && lane!=track->getTargetPlaylistId() && hasPhraseForLane(id,lane);
    }

    bool isBatchSelected(const TrackID& id,const juce::String& lane) const
    {
        auto* track=tracks_.getTrack(id);
        return track && id==trackId_ && isBatchEligible(*track,lane) && batch_.ids.contains(lane);
    }
    void openMenuFromTrackHeader(const TrackID& id,const juce::String& lane,juce::Point<int> screen)
    {
        if(id==trackId_) openPlaylistMenu(lane,screen);
    }
    void selectFromTrackHeader(const TrackID& id,const juce::String& lane,juce::ModifierKeys mods)
    {
        auto* track=tracks_.getTrack(id);
        if(!track || id!=trackId_ || !visiblePlaylistIds(*track).contains(lane)) return;
        grabKeyboardFocus();
        if(batch_.mode || mods.isCtrlDown() || mods.isCommandDown() || mods.isShiftDown())
        {
            clearPhraseForBatch();
            batch_.toggle(lane,eligibleBatchLanes(*track),mods.isShiftDown());
            ++contextGeneration_;
        }
        else if(selectedPlaylist_!=lane)
        {
            selectedPlaylist_=lane;
            selectionStart_=selectionEnd_=-1;
            ++contextGeneration_;
        }
        if(onSelectionChanged) onSelectionChanged();
        repaint();
    }

    void promoteFromTrackHeader(const TrackID& id, const juce::String& laneId)
    {
        if (canPromoteForLane(id, laneId))
            promote();
    }

    void showForTrack(const TrackID& id, double engineRate)
    {
        glide_.stop();
        swipe_.cancel();
        if (id != trackId_) quickSwipe_ = false;
        // Invalidate delayed context actions and inline rename from the previous view.
        touchTap_.cancel();
        ++contextGeneration_;
        renamePlaylistId_.clear();
        renameEditor_.setVisible(false);
        selectionDragging_ = false;
        trackId_ = id;
        sampleRate_ = engineRate > 0 ? engineRate : 44100.0;
        selectedPlaylist_.clear();
        batch_.clear();
        selectionStart_ = selectionEnd_ = -1;
        recalculateView();
        repaint();
    }

    // View origin is the arranger's first visible project sample.
    // x=161 is the plot origin; below it are playlist name/solo controls.
    // Pixel scaling MUST follow the arranger (no independent timebase).
    void followArrangementTimeline(double firstVisibleSample, double pixelsPerSecond)
    {
        if (pixelsPerSecond <= 0.0 || sampleRate_ <= 0.0)
            return;
        followingArrangement_ = true;
        // The inline panel is a CHILD of the horizontally scrolled arranger
        // content (not a pinned viewport widget). Its x=161 is content x=0.
        // Subtracting the viewport's first-visible sample here would scroll
        // alternate takes TWICE and make comp boundaries drift from Main.
        const double start = inlineMode_ ? 0.0
                                         : juce::jmax(0.0, firstVisibleSample);
        const double end = start + (double)juce::jmax(40, getWidth() - 222)
                           * sampleRate_ / pixelsPerSecond;
        if (std::abs(viewStart_ - start) < 0.5 && std::abs(viewEnd_ - end) < 0.5)
            return;
        swipe_.cancel();
        viewStart_ = start;
        viewEnd_ = end;
        viewMaxEnd_ = juce::jmax(viewMaxEnd_, end);
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff110f1d));
        if (!inlineMode_)
        {
            g.setColour(juce::Colour(0xffb98bff));
            g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 10.f, 1.5f);
        }
        auto* track = tracks_.getTrack(trackId_);
        if (!inlineMode_)
        {
            g.setColour(juce::Colours::white);
            g.setFont(juce::Font(16.f, juce::Font::bold));
            g.drawText(track ? track->getName() + "  /  PLAYLISTS" : juce::String("PLAYLISTS"),
                       18, 6, juce::jmax(0, getWidth() - 335), 37, juce::Justification::centredLeft);
            g.setFont(juce::Font(11.f));
            g.setColour(juce::Colour(0xffa9a1be));
            g.drawText(quickSwipe_ ? "Quick Swipe is on. Drag within a take to copy a phrase to the target."
                                   : "Drag a phrase in a take lane and press the up arrow to copy it to the target.",
                       18, 43, juce::jmax(0, getWidth() - 40), 23, juce::Justification::centredLeft);
        }
        if (!track) return;
        const auto& playlists = track->getPlaylists();
        if (!inlineMode_)
        {
            g.setColour(juce::Colour(0xff5f5974));
            g.fillRect(10, 74, getWidth() - 20, 1);
        }
        const int rowHeight = inlineMode_ ? inlineTakeHeight_ : 66;
        const auto dirty = g.getClipBounds();
        // Index the track once per damaged paint, rather than once per take.
        std::map<juce::String,std::vector<AudioClip*>> laneClips;
        for (auto* clip : clips_.getClipsOnTrack(trackId_))
            if (auto* audio=dynamic_cast<AudioClip*>(clip))
                laneClips[audio->getPlaylistId()].push_back(audio);
        int alternateRow = 0;
        for (int i = 0; i < (int)playlists.size(); ++i)
        {
            const auto& p = playlists[(size_t)i];
            if (inlineMode_ && p.id == track->getMainPlaylistId())
                continue; // Main is the owning track's normal clip row
            if (inlineMode_ && alternateRow >= TrackPlaylistInlineLayoutCore::maxTakeRows) break;
            const int y = inlineMode_ ? alternateRow++ * rowHeight
                                      : 81 + i * rowHeight - scrollY_;
            if (y >= dirty.getBottom()) break;
            if (y + rowHeight <= dirty.getY() || y + rowHeight < (inlineMode_ ? 0 : 76)
                || y >= getHeight() - (inlineMode_ ? 0 : 22)) continue;
            const bool main = p.id == track->getMainPlaylistId();
            const bool target = p.id == track->getTargetPlaylistId();
            const bool solo = p.id == track->getAuditionPlaylistId();
            const bool selected = p.id == selectedPlaylist_;
            const bool batchSelected=batch_.ids.contains(p.id) && isBatchEligible(*track,p.id);
            auto row = juce::Rectangle<int>(10, y, getWidth() - 20,
                                            juce::jmax(1, rowHeight - 4));
            g.setColour(main ? juce::Colour(0xff31204c) :
                        selected ? juce::Colour(0xff23233a) : juce::Colour(0xff191829));
            g.fillRoundedRectangle(row.toFloat(), 6.f);
            g.setColour(batchSelected ? juce::Colour(0xff33db9a) :
                        target ? juce::Colour(0xffb985ff) : juce::Colour(0xff413b5c));
            g.drawRoundedRectangle(row.toFloat(), 6.f, batchSelected || target ? 1.5f : 0.8f);
            g.setFont(juce::Font(12.f, juce::Font::bold));
            g.setColour(target ? juce::Colours::white : juce::Colour(0xffbbb5d5));
            if(batchSelected)
            {
                g.setColour(juce::Colour(0xff33db9a));
                g.fillEllipse(13.f,float(y+rowHeight/2-4),8.f,8.f);
                g.setColour(juce::Colour(0xffbbb5d5));
            }
            g.drawText(p.name, batchSelected?25:18, y + juce::jmax(3, rowHeight / 10), batchSelected?98:105,
                       juce::jmin(23, rowHeight / 2),
                       juce::Justification::centredLeft, true);
            g.setFont(juce::Font(10.f));
            g.setColour(juce::Colour(0xffa393c9));
            if (rowHeight >= 54)
                g.drawText(main && target ? "MAIN / TARGET" : main ? "MAIN" : target ? "TARGET" : "TAKE",
                           18, y + rowHeight - 27, 105, 16,
                           juce::Justification::centredLeft);
            auto soloRect = juce::Rectangle<int>(126,
                y + juce::jmax(0, (rowHeight - 25) / 2), 27, 25);
            g.setColour(solo ? juce::Colour(0xff33db9a) : juce::Colour(0xff3c3456));
            g.fillRoundedRectangle(soloRect.toFloat(), 4.f);
            g.setColour(solo ? juce::Colours::black : juce::Colours::white);
            g.drawText("S", soloRect, juce::Justification::centred);

            const auto timeline = getTimelineBounds(y);
            g.setColour(juce::Colour(0xff0e111c));
            g.fillRoundedRectangle(timeline.toFloat(), 3.f);
            g.saveState();
            g.reduceClipRegion(timeline);
            const auto found=laneClips.find(p.id);
            if (found!=laneClips.end()) for (auto* audio : found->second)
            {
                const auto first=audio->getStartPosition();
                const auto length=audio->getProcessedTimelineLength();
                if (first<0 || length<=0 || first>std::numeric_limits<int64_t>::max()-length) continue;
                const double x1=xForSample(static_cast<double>(first));
                const double x2=xForSample(static_cast<double>(first+length));
                if (!std::isfinite(x1) || !std::isfinite(x2) || x2<=x1
                    || x2<=dirty.getX() || x1>=dirty.getRight()) continue;
                const auto visibleBody=juce::Rectangle<float>(
                    static_cast<float>(std::max(x1,static_cast<double>(dirty.getX()))),
                    static_cast<float>(y+8),
                    static_cast<float>(std::min(x2,static_cast<double>(dirty.getRight()))
                        -std::max(x1,static_cast<double>(dirty.getX()))),
                    static_cast<float>(juce::jmax(10,rowHeight-16)));
                g.setColour(main ? juce::Colour(0xff6642b6) : juce::Colour(0xff315977));
                g.fillRect(visibleBody);
                drawCachedWaveform(g,*audio,x1,x2,y+8,juce::jmax(10,rowHeight-16));
            }
            if (selected && selectionStart_ >= 0 && selectionEnd_ > selectionStart_)
            {
                auto xa = xForSample((double)selectionStart_);
                auto xb = xForSample((double)selectionEnd_);
                g.setColour(juce::Colour(0x7055eaff));
                g.fillRect(juce::Rectangle<float>(xa, (float)y + 3.f,
                    juce::jmax(1.f, xb - xa), (float)juce::jmax(1, rowHeight - 6)));
                g.setColour(juce::Colour(0xff90eeff));
                g.drawLine(xa, (float)y + 2.f,
                    xa, (float)y + rowHeight - 4.f, 1.5f);
                g.drawLine(xb, (float)y + 2.f,
                    xb, (float)y + rowHeight - 4.f, 1.5f);
            }
            if (quickSwipe_ && !target && !main && !batch_.mode && batch_.ids.isEmpty()
                && touchMoveArmedLane_.isEmpty() && track->getAuditionPlaylistId().isEmpty())
            {
                // Keep the indicator in view even on a long, scrolled session.
                auto visible = timeline;
                if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
                    visible = visible.getIntersection(getLocalArea(viewport, viewport->getLocalBounds()));
                g.setColour(juce::Colour(0xfffb70bc));
                g.drawHorizontalLine(timeline.getY(), (float) timeline.getX(), (float) timeline.getRight());
                g.setFont(juce::Font(juce::FontOptions(10.f, juce::Font::bold)));
                g.drawText("QUICK SWIPE", visible.reduced(4, 1), juce::Justification::topLeft, true);
            }
            if (touchMoveArmedLane_==p.id && touchMoveArmedGeneration_==contextGeneration_)
            {
                g.setColour(juce::Colour(0xff90eeff));
                g.drawRect(timeline,1);
                g.setFont(juce::Font(11.f,juce::Font::bold));
                g.drawText(touchTrimArmed_?"Drag a clip edge to trim":"Drag a clip to move",
                    timeline.reduced(4),juce::Justification::centredTop,true);
            }
            if (moveDrag_.active && moveDrag_.previewLane==p.id && moveDrag_.preview>=0
                && moveDrag_.generation==contextGeneration_)
            {
                const auto bounds=timelineEditBounds(moveDrag_.preview);
                const auto x1=xForSample(static_cast<double>(bounds.first));
                const auto x2=xForSample(static_cast<double>(bounds.second));
                const auto ghost=juce::Rectangle<float>(x1,float(y+8),juce::jmax(1.f,x2-x1),float(juce::jmax(10,rowHeight-16)));
                g.setColour(juce::Colour(0x6055eaff));g.fillRect(ghost);
                g.setColour(juce::Colour(0xff90eeff));g.drawRect(ghost,1.f);
            }
            g.restoreState();

            auto arrow = getArrowBounds(y);
            const bool canPromote = canPromoteForLane(trackId_,p.id);
            g.setColour(canPromote ? juce::Colour(0xffb88cff) : juce::Colour(0xff413b59));
            g.fillRoundedRectangle(arrow.toFloat(), 4.f);
            g.setColour(canPromote ? juce::Colours::black : juce::Colour(0xffaaa0c3));
            g.setFont(juce::Font(17.f, juce::Font::bold));
            g.drawText(juce::CharPointer_UTF8("↑"), arrow, juce::Justification::centred);
        }
        if (!inlineMode_)
        {
            g.setColour(juce::Colour(0xff87829c));
            g.setFont(juce::Font(10.f));
            g.drawText("Source WAVs and alternate takes are preserved when the project closes.",
                       18, getHeight() - 22, getWidth() - 30, 19, juce::Justification::centredLeft);
        }
    }

    void focusLost(FocusChangeType) override { swipe_.cancel(); }

    void resized() override
    {
        swipe_.cancel();
        closeButton_.setBounds(getWidth() - 82, 12, 70, 28);
        duplicateButton_.setBounds(getWidth() - 235, 12, 145, 28);
        newButton_.setBounds(getWidth() - 367, 12, 125, 28);
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        const auto mods = key.getModifiers();
        if (key.getKeyCode() == juce::KeyPress::escapeKey)
        {
            swipe_.cancel();
            if (moveDrag_.active || touchMoveArmedLane_.isNotEmpty())
            {
                moveDrag_={};touchMoveArmedLane_.clear();touchTap_.cancel();
                ++contextGeneration_;repaint();return true;
            }
            if (selectionDragging_)
            {
                selectionDragging_ = false;
                selectionStart_ = selectionEnd_ = -1;
                ++contextGeneration_;
                if (onSelectionChanged) onSelectionChanged();
                repaint();
                return true;
            }
            if(batch_.mode || !batch_.ids.isEmpty())
            {
                batch_.clear();
                ++contextGeneration_;
                if(onSelectionChanged) onSelectionChanged();
                repaint();
                return true;
            }
            if (auto* track = tracks_.getTrack(trackId_))
            {
                if (track->getAuditionPlaylistId().isNotEmpty())
                {
                    if (modificationAllowed() && track->soloPlaylistLane({}))
                        notifyMutation();
                    return true;
                }
            }
            // Escape leaves the clip and playlist metadata untouched.
            if (onClose) onClose();
            return true;
        }
        // Let the host route Ctrl/Command chords (including Save As/Undo).
        // Playlist-local equivalents must not consume those global actions.
        if (mods.isCtrlDown() || mods.isCommandDown()) return false;
        if (!mods.isShiftDown() && !mods.isAltDown() && !mods.isCtrlDown()
            && !mods.isCommandDown()
            && (key.getKeyCode()==juce::KeyPress::upKey || key.getKeyCode()==juce::KeyPress::downKey))
        {
            return navigateTake(key.getKeyCode()==juce::KeyPress::upKey?-1:1);
        }
        if (mods.isShiftDown() && mods.isAltDown()
            && key.getKeyCode() == juce::KeyPress::upKey)
        {
            promote(); // Existing APEX comp-promotion equivalent
            return true;
        }
        if (mods.isShiftDown() && mods.isAltDown() && key.getKeyCode()=='M')
        {
            movePhrase(); // APEX keyboard equivalent; does not change the host's global shortcuts.
            return true;
        }
        if (mods.isShiftDown() && !mods.isAltDown()
            && key.getKeyCode() == 'S' && selectedPlaylist_.isNotEmpty())
        {
            if (auto* track = tracks_.getTrack(trackId_))
                if (modificationAllowed() && visiblePlaylistIds(*track).contains(selectedPlaylist_)
                    && track->soloPlaylistLane(selectedPlaylist_))
                    notifyMutation();
            return true;
        }
        if (mods.isShiftDown() && !mods.isAltDown() && key.getKeyCode() == juce::KeyPress::rightKey)
        {
            if (auto* track = tracks_.getTrack(trackId_))
                if (modificationAllowed() && track->showPlaylistAsMain(track->getTargetPlaylistId()))
                    notifyMutation();
            return true;
        }
        return false;
    }

    const Track::Playlist* playlistAtY(int y, int& rowTop) const
    {
        auto* track = tracks_.getTrack(trackId_);
        if (!track) return nullptr;
        const int firstY = inlineMode_ ? 0 : 81;
        const int rowHeight = inlineMode_ ? inlineTakeHeight_ : 66;
        const int contentY = y + (inlineMode_ ? 0 : scrollY_) - firstY;
        if (contentY < 0) return nullptr;
        int targetRow = contentY / rowHeight;
        // Match the rendered lane cap and do not hit hidden rows below the viewport.
        if (y < 0 || y >= getHeight() - (inlineMode_ ? 0 : 22)
            || (!inlineMode_ && y < firstY)
            || (inlineMode_ && targetRow >= TrackPlaylistInlineLayoutCore::maxTakeRows))
            return nullptr;
        for (const auto& p : track->getPlaylists())
        {
            if (inlineMode_ && p.id == track->getMainPlaylistId())
                continue;
            if (targetRow-- == 0)
            {
                rowTop = firstY + contentY / rowHeight * rowHeight
                         - (inlineMode_ ? 0 : scrollY_);
                return &p;
            }
        }
        return nullptr;
    }

    // Whole-clip selection uses the processed timeline extent, not the
    // unprocessed source length. Do not guess which clip owns an overlap.
    bool selectWholeClipAtSample(const juce::String& lane,int64_t sample)
    {
        const auto* track=tracks_.getTrack(trackId_);
        if (!track || sample<0 || batch_.mode || !batch_.ids.isEmpty()
            || !visiblePlaylistIds(*track).contains(lane)) return false;
        const AudioClip* hit=nullptr;
        int64_t start=0,end=0;
        for (auto* item:clips_.getClipsOnTrack(trackId_))
        {
            if (!item || item->getPlaylistId()!=lane) continue;
            const auto* audio=dynamic_cast<const AudioClip*>(item);
            if (!audio) continue;
            const int64_t a=audio->getStartPosition(),length=audio->getProcessedTimelineLength();
            if (a<0 || length<=0 || a>std::numeric_limits<int64_t>::max()-length)
                return false;
            const auto b=a+length;
            if (sample<a || sample>=b) continue;
            if (hit) return false;
            hit=audio;start=a;end=b;
        }
        if (!hit) return false;
        selectionDragging_=false;
        selectedPlaylist_=lane;
        selectionStart_=start;selectionEnd_=end;dragAnchor_=start;
        ++contextGeneration_;
        grabKeyboardFocus();
        if (onSelectionChanged) onSelectionChanged();
        repaint();
        return true;
    }

    bool trimSelectedClipToHighlight()
    {
        auto* track=tracks_.getTrack(trackId_);
        if (!track || !hasPhraseForLane(trackId_,selectedPlaylist_)
            || selectedPlaylist_==track->getMainPlaylistId()
            || track->getAuditionPlaylistId().isNotEmpty()) return false;
        if (!onTrimChecked || !onTrimChecked(trackId_,selectedPlaylist_,selectionStart_,selectionEnd_))
        {reportError("Cannot safely trim this alternate clip to the highlight.");return false;}
        notifyMutation();
        return true;
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (ApexPointerPolicy::isDirect(e)) return; // preserve direct-touch gesture policy
        if (batch_.mode || !batch_.ids.isEmpty() || e.mods.isShiftDown()
            || e.mods.isCtrlDown() || e.mods.isCommandDown() || e.mods.isAltDown()
            || e.mods.isPopupMenu()) return;
        int y = 0;
        if (const auto* playlist = playlistAtY(e.y, y))
        {
            if (e.x>=12 && e.x<126)
                beginRename(playlist->id, playlist->name, y);
            else if (getTimelineBounds(y).contains(e.getPosition()))
                selectWholeClipAtSample(playlist->id,sampleForX(e.x));
        }
    }

    int touchControlAt(const juce::MouseEvent& e,juce::String& lane) const
    {
        int y=0;
        const auto* playlist=playlistAtY(e.y,y);
        if(!playlist) return 0;
        lane=playlist->id;
        if(e.mods.isPopupMenu()) return 4;
        if(juce::Rectangle<int>(126,y+juce::jmax(0,
            ((inlineMode_?inlineTakeHeight_:66)-25)/2),27,25).contains(e.getPosition())) return 2;
        if(getArrowBounds(y).contains(e.getPosition())) return 3;
        if(e.x<158) return 1;
        return 0;
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const bool ordinaryPress = !swipe_.active() && !selectionDragging_ && !moveDrag_.active
            && touchMoveArmedLane_.isEmpty() && !touchTap_.active();
        swipe_.cancel();
        const bool braking = ApexPointerPolicy::shouldKineticPan(e) && glide_.y.active();
        glide_.stop();
        if (moveDrag_.active)
        {
            if (moveDrag_.direct && ApexPointerPolicy::isDirect(e))
            {
                // A second finger cancels, but drain both releases through
                // the existing touch gate so neither becomes a phrase tap.
                juce::String lane;
                const int control=touchControlAt(e,lane);
                touchTap_.begin(lane,control,e.source.getIndex());
                touchTap_.cancel();moveDrag_={};repaint();return;
            }
            moveDrag_={};repaint();
        }
        if (!ApexPointerPolicy::isDirect(e)) touchMoveArmedLane_.clear();
        if (!ApexPointerPolicy::isDirect(e) && e.mods.isAltDown() && e.mods.isLeftButtonDown()
            && !e.mods.isPopupMenu() && !e.mods.isCtrlDown() && !e.mods.isCommandDown())
        {
            int y=0;
            const auto* lane=playlistAtY(e.y,y);
            if(lane && getTimelineBounds(y).contains(e.getPosition()))
            {
                beginTimelineMove(lane->id,sampleForX(e.x),e.source.getIndex(),false,e.mods.isShiftDown());
                return;
            }
        }
        if(ApexPointerPolicy::isDirect(e))
        {
            juce::String lane;
            const int control=touchControlAt(e,lane);
            const bool first=!touchTap_.active();
            if(first)
            {
                touchGeneration_=contextGeneration_;
                touchLastScreen_=e.getScreenPosition();
                touchControl_=control;
                if (control != 0 && ApexPointerPolicy::shouldKineticPan(e))
                    glide_.y.begin(scrollLimits().x, glide_.now());
            }
            touchTap_.begin(lane,control,e.source.getIndex());
            if (first && braking)
            {
                // The press that stops moving lanes cannot promote/solo a take
                // or begin a phrase. A fresh vertical drag may continue.
                touchTap_.gate.eligible = false;
                if (control == 0)
                {
                    touchControl_ = -1;
                    glide_.y.begin(scrollLimits().x, glide_.now());
                }
                return;
            }
            if (first && touchMoveArmedLane_.isNotEmpty())
            {
                const bool armed=touchMoveArmedGeneration_==contextGeneration_
                    && lane==touchMoveArmedLane_ && control==0;
                const bool trim=touchTrimArmed_;
                touchMoveArmedLane_.clear();touchTrimArmed_=false;
                if (armed)
                {
                    int y=0;const auto* row=playlistAtY(e.y,y);
                    if (row && getTimelineBounds(y).contains(e.getPosition()))
                    {
                        beginTimelineMove(lane,sampleForX(e.x),e.source.getIndex(),true,trim);
                        if (!moveDrag_.active) touchTap_.cancel();
                        repaint();return;
                    }
                }
                repaint();
            }
            if(!first)
            {
                if(selectionDragging_)
                {
                    selectionDragging_=false;
                    selectionStart_=selectionEnd_=-1;
                    ++contextGeneration_;
                    if(onSelectionChanged) onSelectionChanged();
                    repaint();
                }
                return;
            }
            if(control!=0) return; // commit controls on release, never on press
        }
        handlePlaylistPress(e);
        if (ordinaryPress && quickSwipe_ && selectionDragging_)
        {
            if (const auto* track = tracks_.getTrack(trackId_))
            {
                swipeSource_ = selectedPlaylist_;
                swipeTarget_ = track->getTargetPlaylistId();
                swipe_.begin(swipeAllowed(e), swipeContext(e));
            }
        }
    }

    void handlePlaylistPress(const juce::MouseEvent& e)
    {
        auto* track = tracks_.getTrack(trackId_);
        if (!track) return;
        int y = 0;
        const auto* playlist = playlistAtY(e.y, y);
        if (!playlist) return;
        const auto playlistId = playlist->id;
        if (e.mods.isPopupMenu())
        {
            openPlaylistMenu(playlistId, e.getScreenPosition());
            return;
        }
        if (juce::Rectangle<int>(126, y + juce::jmax(0,
                ((inlineMode_ ? inlineTakeHeight_ : 66) - 25) / 2), 27, 25)
                .contains(e.getPosition()))
        {
            if(modificationAllowed() && track->soloPlaylistLane(playlistId))
                notifyMutation();
            return;
        }
        if (getArrowBounds(y).contains(e.getPosition()))
        {
            if (playlistId == selectedPlaylist_) promote();
            return;
        }
        if (e.x < 158)
        {
            if(batch_.mode || e.mods.isCtrlDown() || e.mods.isCommandDown() || e.mods.isShiftDown())
            {
                clearPhraseForBatch();
                batch_.toggle(playlistId,eligibleBatchLanes(*track),e.mods.isShiftDown());
                ++contextGeneration_;
                if(onSelectionChanged) onSelectionChanged();
                grabKeyboardFocus();
                repaint();
                return;
            }
            selectFromTrackHeader(trackId_,playlistId,e.mods);
            repaint();
            return;
        }
        if (getTimelineBounds(y).contains(e.getPosition()))
        {
            // Batch lane selection is separate from phrase selection.
            if (batch_.mode || !batch_.ids.isEmpty()) return;
            ++contextGeneration_;
            selectedPlaylist_ = playlistId;
            dragAnchor_ = sampleForX(e.x);
            selectionStart_ = selectionEnd_ = dragAnchor_;
            selectionDragging_ = true;
            grabKeyboardFocus();
            if (onSelectionChanged) onSelectionChanged();
            repaint();
        }
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (swipe_.active())
            swipe_.drag(swipeContext(e), (float) e.getDistanceFromDragStartX(),
                        (float) e.getDistanceFromDragStartY(), swipeAllowed(e));
        if (moveDrag_.active)
        {
            if(ApexPointerPolicy::isDirect(e)==moveDrag_.direct && e.source.getIndex()==moveDrag_.pointer
                && (!moveDrag_.direct || !touchTap_.gate.blocked) && timelineMoveContextValid())
            {
                int y=0;const auto* lane=playlistAtY(e.y,y);
                const bool inside=lane && getTimelineBounds(y).contains(e.getPosition())
                    && timelineDropLaneAllowed(lane->id);
                moveDrag_.previewLane=inside?lane->id:juce::String();
                moveDrag_.preview=inside?timelineMoveDestination(sampleForX(e.x)):-1;
                repaint();
            }
            return;
        }
        if(ApexPointerPolicy::isDirect(e) && touchTap_.active())
        {
            touchTap_.move(e.source.getIndex(),e.getDistanceFromDragStartX(),e.getDistanceFromDragStartY());
            const auto now=e.getScreenPosition();
            if(touchControl_!=0)
            {
                if(!touchTap_.gate.eligible && !touchTap_.gate.blocked
                    && touchTap_.gate.activeCount==1 && ApexPointerPolicy::shouldKineticPan(e))
                {
                    const int delta=now.y-touchLastScreen_.y;
                    if(inlineMode_ && onTimelineVerticalScroll)
                        onTimelineVerticalScroll(float(delta)/120.f);
                    else if(auto* track=tracks_.getTrack(trackId_))
                    {
                        const int available=juce::jmax(0,(int)track->getPlaylists().size()*66-(getHeight()-105));
                        scrollY_=juce::jlimit(0,available,scrollY_-delta);
                        repaint();
                    }
                    glide_.y.sample(scrollLimits().x, glide_.now());
                }
                touchLastScreen_=now;
                return;
            }
            if(touchTap_.gate.blocked || touchTap_.gate.sourceIndex!=e.source.getIndex()) return;
        }
        if (!selectionDragging_) return;
        const auto current = sampleForX(e.x);
        selectionStart_ = juce::jmin(dragAnchor_, current);
        selectionEnd_ = juce::jmax(dragAnchor_, current);
        if (onSelectionChanged) onSelectionChanged();
        repaint();
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        const bool copySwipe = swipe_.active()
            && swipe_.finish(swipeContext(e), (float) e.getDistanceFromDragStartX(),
                             (float) e.getDistanceFromDragStartY(), swipeAllowed(e), confirmedLift(e));
        if (moveDrag_.active)
        {
            int y=0;
            const auto* lane=playlistAtY(e.y,y);
            const bool valid=ApexPointerPolicy::isDirect(e)==moveDrag_.direct
                && e.source.getIndex()==moveDrag_.pointer
                && (!moveDrag_.direct || (!touchTap_.gate.blocked && touchTap_.gate.activeCount==1))
                && lane && timelineDropLaneAllowed(lane->id) && getTimelineBounds(y).contains(e.getPosition())
                && timelineMoveContextValid()
                && (moveDrag_.edge!=0?std::abs(e.getDistanceFromDragStartX()):
                    std::max(std::abs(e.getDistanceFromDragStartX()),std::abs(e.getDistanceFromDragStartY())))
                    >=(moveDrag_.direct?8:3);
            const auto drag=moveDrag_;
            const auto dropLane=valid?lane->id:juce::String();
            const auto destination=valid?timelineMoveDestination(sampleForX(e.x)):-1;
            const auto bounds=destination>=0?timelineEditBounds(destination)
                :std::make_pair(drag.start,drag.start+drag.length);
            if (drag.direct)
            {
                touchTap_.cancel();
                touchTap_.release(lane?lane->id:juce::String(),0,e.source.getIndex(),
                    e.getDistanceFromDragStartX(),e.getDistanceFromDragStartY());
            }
            moveDrag_={};
            if(valid && destination>=0 && bounds.first<bounds.second
                && (dropLane!=drag.lane || bounds.first!=drag.start || bounds.second!=drag.start+drag.length))
            {
                const bool accepted=drag.edge!=0
                    ? (onTrimChecked && onTrimChecked(trackId_,drag.lane,bounds.first,bounds.second))
                    : dropLane!=drag.lane
                        ? (onCrossLaneMoveChecked && onCrossLaneMoveChecked(trackId_,drag.lane,dropLane,drag.id,drag.start,destination))
                        : (onTimelineMoveChecked && onTimelineMoveChecked(trackId_,drag.lane,drag.id,drag.start,destination));
                if(accepted)
                {
                    selectedPlaylist_=dropLane;
                    selectionStart_=bounds.first;selectionEnd_=bounds.second;
                    notifyMutation();if(onSelectionChanged)onSelectionChanged();
                }
                else reportError(drag.edge!=0?"Cannot safely trim this alternate clip.":"Cannot safely move this alternate clip.");
            }
            repaint();return;
        }
        if(ApexPointerPolicy::isDirect(e) && touchTap_.active())
        {
            juce::String lane;
            const int control=touchControlAt(e,lane);
            const bool phrase=touchControl_==0 && !touchTap_.gate.blocked
                && touchTap_.gate.sourceIndex==e.source.getIndex();
            if (!phrase && touchControl_ != 0 && !touchTap_.gate.blocked
                && !touchTap_.gate.eligible && touchTap_.gate.activeCount == 1
                && touchTap_.gate.sourceIndex == e.source.getIndex()
                && touchGeneration_ == contextGeneration_ && ApexPointerPolicy::shouldKineticPan(e))
                glide_.release();
            const bool activate=touchTap_.release(lane,control,e.source.getIndex(),
                e.getDistanceFromDragStartX(),e.getDistanceFromDragStartY());
            if(activate && touchGeneration_==contextGeneration_ && isVisible())
                handlePlaylistPress(e);
            if(!phrase) return;
            if(selectionDragging_)
            {
                const auto current=sampleForX(e.x);
                selectionStart_=juce::jmin(dragAnchor_,current);
                selectionEnd_=juce::jmax(dragAnchor_,current);
            }
        }
        if (!selectionDragging_) return;
        selectionDragging_ = false;
        if (copySwipe)
        {
            const auto last = sampleForX(e.x);
            selectionStart_ = juce::jmin(dragAnchor_, last);
            selectionEnd_ = juce::jmax(dragAnchor_, last);
            // Keep manual promotion available for complex highlights. Only a
            // continuous source interval can be substituted automatically.
            if (hasContinuousSwipeSource()) promote();
        }
        if (onSelectionChanged) onSelectionChanged();
        repaint();
    }
    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& w) override
    {
        swipe_.cancel();
        glide_.stop();
        auto* track = tracks_.getTrack(trackId_);
        if (!track) return;
        // The entire song cannot be a single fixed-width timeline: phrases
        // become only a few pixels in a long session. Ctrl+wheel zooms at
        // the pointer, Shift+wheel pans, plain wheel scrolls take lanes.
        if (event.mods.isCtrlDown() || event.mods.isCommandDown())
        {
            if (followingArrangement_ && onTimelineZoom)
            {
                onTimelineZoom(w.deltaY > 0.0f);
                return;
            }
            const double previousSpan = juce::jmax(1.0, viewEnd_ - viewStart_);
            const double span = juce::jlimit(
                juce::jmax(64.0, sampleRate_ * 0.05), viewMaxEnd_,
                previousSpan * std::pow(1.5, -(double)w.deltaY * 3.0));
            const double fraction = juce::jlimit(0.0, 1.0,
                ((double)event.x - 161.0) / (double)juce::jmax(40, getWidth() - 222));
            const double sampleUnderPointer = viewStart_ + previousSpan * fraction;
            viewStart_ = juce::jlimit(0.0, juce::jmax(0.0, viewMaxEnd_ - span),
                                      sampleUnderPointer - fraction * span);
            viewEnd_ = viewStart_ + span;
        }
        else if (event.mods.isShiftDown())
        {
            if (followingArrangement_ && onTimelinePan)
            {
                onTimelinePan(w.deltaY);
                return;
            }
            const double span = viewEnd_ - viewStart_;
            viewStart_ = juce::jlimit(0.0, juce::jmax(0.0, viewMaxEnd_ - span),
                                      viewStart_ - (double)w.deltaY * span * 0.3);
            viewEnd_ = viewStart_ + span;
        }
        else if (!inlineMode_)
        {
            const int available = juce::jmax(0, (int)track->getPlaylists().size() * 66
                                                 - (getHeight() - 105));
            scrollY_ = juce::jlimit(0, available, scrollY_ - juce::roundToInt(w.deltaY * 120.f));
        }
        else if (onTimelineVerticalScroll)
        {
            onTimelineVerticalScroll(w.deltaY);
            return;
        }
        repaint();
    }

private:
    QuickSwipeGesture::Context swipeContext(const juce::MouseEvent& e) const
    {
        const auto* track = tracks_.getTrack(trackId_);
        return {e.source.getIndex(), (int) ApexPointerPolicy::kind(e),
                juce::Desktop::getInstance().getMouseButtonClickCounter(), contextGeneration_,
                track ? track->playlistVisibilityRevision() : 0};
    }

    bool swipeAllowed(const juce::MouseEvent& e) const
    {
        if (!quickSwipe_ || !selectionDragging_ || !onPromoteChecked || !structureAllowed()
            || !isShowing() || !isEnabled() || isCurrentlyBlockedByAnotherModalComponent()
            || batch_.mode || !batch_.ids.isEmpty() || moveDrag_.active || touchMoveArmedLane_.isNotEmpty()
            || e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu() || !e.mods.isLeftButtonDown()
            || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1)
            return false;
        if (ApexPointerPolicy::isDirect(e) && (touchTap_.gate.blocked || touchTap_.gate.activeCount != 1
            || touchTap_.gate.sourceIndex != e.source.getIndex())) return false;

        int y = 0;
        const auto* lane = playlistAtY(e.y, y);
        const auto* track = tracks_.getTrack(trackId_);
        return track && lane && lane->id == swipeSource_ && selectedPlaylist_ == swipeSource_
            && getTimelineBounds(y).contains(e.getPosition()) && swipeSource_ != swipeTarget_
            && swipeTarget_.isNotEmpty() && track->getTargetPlaylistId() == swipeTarget_
            && track->getMainPlaylistId() != swipeSource_ && track->getAuditionPlaylistId().isEmpty();
    }

    bool confirmedLift(const juce::MouseEvent& e) const
    {
       #if JUCE_IOS
        if (ApexPointerPolicy::isDirect(e))
        {
            auto* peer = getPeer();
            return peer && bool(peer->getComponent().getProperties()["apexContactEnded"]);
        }
       #elif JUCE_ANDROID
        // Only check on release. Older hosts fall back to manual promotion.
        auto* env = juce::getEnv();
        if (!env) return false;
        const auto activity = juce::getMainActivity();
        if (!activity) return false;
        const juce::LocalRef<jclass> cls(env->GetObjectClass(activity.get()));
        if (!cls) { env->ExceptionClear(); return false; }
        const auto method = env->GetMethodID(cls.get(), "apexReleasedPointerId", "()I");
        if (!method) { env->ExceptionClear(); return false; }
        const auto released = env->CallIntMethod(activity.get(), method);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return released == e.source.getIndex();
       #else
        juce::ignoreUnused(e);
       #endif
        return true;
    }

    bool hasContinuousSwipeSource() const
    {
        for (auto* clip : clips_.getClipsOnTrack(trackId_))
            if (const auto* audio = dynamic_cast<const AudioClip*>(clip))
                if (audio->getPlaylistId() == swipeSource_ && !audio->isMuted()
                    && QuickSwipeGesture::covers(audio->getStartPosition(), audio->getProcessedTimelineLength(),
                                                selectionStart_, selectionEnd_))
                    return true;
        return false;
    }

    static bool isBatchEligible(const Track& track,const juce::String& id)
    {
        return id.isNotEmpty() && id!="main" && id!=track.getMainPlaylistId()
            && id!=track.getTargetPlaylistId();
    }
    juce::StringArray visiblePlaylistIds(const Track& track) const
    {
        juce::StringArray result;
        for(const auto& lane:track.getPlaylists())
        {
            if(inlineMode_ && lane.id==track.getMainPlaylistId()) continue;
            if(inlineMode_ && result.size()>=TrackPlaylistInlineLayoutCore::maxTakeRows) break;
            result.add(lane.id);
        }
        return result;
    }
    juce::StringArray eligibleBatchLanes(const Track& track) const
    {
        auto result=visiblePlaylistIds(track);
        for(int i=result.size()-1;i>=0;--i)
            if(!isBatchEligible(track,result[i])) result.remove(i);
        return result;
    }
    void clearPhraseForBatch()
    {
        selectedPlaylist_.clear();
        selectionStart_ = selectionEnd_ = -1;
        selectionDragging_ = false;
    }
    bool navigateTake(int direction)
    {
        auto* track=tracks_.getTrack(trackId_);
        if(!track || selectionDragging_ || batch_.mode || !batch_.ids.isEmpty()) return false;
        const auto visible=visiblePlaylistIds(*track);
        if(visible.isEmpty()) return false;
        const auto current=visible.indexOf(selectedPlaylist_);
        const int next=current<0?(direction<0?visible.size()-1:0)
            :juce::jlimit(0,visible.size()-1,current+direction);
        const auto id=visible[next];
        if (id!=selectedPlaylist_)
        {
            selectedPlaylist_=id; // Keep the identical project-time phrase.
            ++contextGeneration_;
            if (onSelectionChanged) onSelectionChanged();
        }
        if (inlineMode_ && onRevealTake) onRevealTake(next*inlineTakeHeight_,inlineTakeHeight_);
        if(!inlineMode_)
        {
            const int top=next*66;
            const int available=juce::jmax(0,getHeight()-105);
            if(top<scrollY_) scrollY_=top;
            else if(top+66>scrollY_+available) scrollY_=juce::jmax(0,top+66-available);
        }
        repaint();
        return true;
    }
    void confirmBatchRemoval(const juce::StringArray& ids)
    {
        auto* track=tracks_.getTrack(trackId_);
        if(!track || ids.isEmpty() || !modificationAllowed(true)
            || track->getAuditionPlaylistId().isNotEmpty()) return;
        const auto eligible=eligibleBatchLanes(*track);
        for(const auto& id:ids) if(!eligible.contains(id)) return;
        const auto originTrack=trackId_;
        const auto generation=++contextGeneration_;
        const auto manifest=track->getPlaylistState();
        // Bind the confirmation to the exact take membership shown at opening.
        std::set<ClipID> members;
        for(auto* clip:clips_.getClipsOnTrack(trackId_))
            if(clip && ids.contains(clip->getPlaylistId())) members.insert(clip->getID());
        juce::Component::SafePointer<TrackPlaylistPanel> safe(this);
        juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::WarningIcon,
            "Delete Selected Playlists", "Remove "+juce::String(ids.size())+" selected take(s) and their clips from this session? Original audio files remain on disk. Undo restores the takes.",
            "Delete", "Cancel", this,
            juce::ModalCallbackFunction::create([safe,originTrack,generation,manifest,ids,members](int result)
            {
                if(result!=1 || !safe || safe->trackId_!=originTrack
                    || safe->contextGeneration_!=generation || !safe->modificationAllowed(true)
                    || !safe->onEditChecked) return;
                auto* t=safe->tracks_.getTrack(originTrack);
                if(!t || !t->getPlaylistState().isEquivalentTo(manifest)
                    || t->getAuditionPlaylistId().isNotEmpty()) return;
                std::set<ClipID> actual;
                for(auto* clip:safe->clips_.getClipsOnTrack(originTrack))
                    if(clip && ids.contains(clip->getPlaylistId())) actual.insert(clip->getID());
                if(actual!=members) return;
                if(safe->onEditChecked(originTrack,ids,{}))
                {
                    if(ids.contains(safe->selectedPlaylist_))
                    {
                        safe->selectedPlaylist_.clear();
                        safe->selectionStart_=safe->selectionEnd_=-1;
                    }
                    safe->batch_.clear();
                    safe->notifyMutation();
                    if(safe->onSelectionChanged) safe->onSelectionChanged();
                }
                else safe->reportError("The selected playlists could not be removed safely. Check locks and source audio.");
            }));
    }

    void beginRename(const juce::String& id, const juce::String& name, int y)
    {
        if (!modificationAllowed(true)) return;
        renamePlaylistId_ = id;
        renameOriginalName_=name;
        if (auto* track=tracks_.getTrack(trackId_))
        { renameManifest_=track->getPlaylistState(); renameAudition_=track->getAuditionPlaylistId(); }
        renameEditor_.setText(name, false);
        renameEditor_.setBounds(18, y + 4, 106, 28);
        renameEditor_.setVisible(true);
        renameEditor_.toFront(true);
        renameEditor_.grabKeyboardFocus();
        renameEditor_.selectAll();
    }
    void commitRename()
    {
        if (renamePlaylistId_.isEmpty()) return;
        const auto id = renamePlaylistId_;
        renamePlaylistId_.clear();
        const auto text = renameEditor_.getText().trim();
        renameEditor_.setVisible(false);
        if (!modificationAllowed(true)) return;
        if (text.isEmpty()) return;
        auto* track=tracks_.getTrack(trackId_);
        if (!track || !track->getPlaylistState().isEquivalentTo(renameManifest_)
            || track->getAuditionPlaylistId()!=renameAudition_)
        { reportError("The playlist changed while its name editor was open. Please try again."); return; }
        if (text==renameOriginalName_) return;
        if (onEditChecked && onEditChecked(trackId_,{id},text)) notifyMutation();
        else reportError("The playlist could not be renamed. Check for a duplicate name or a changed project.");
    }
    void recalculateView(bool resetViewport = true)
    {
        double fullExtent = sampleRate_ * 12.0;
        for (auto* clip : clips_.getClipsOnTrack(trackId_))
            if (clip)
                fullExtent = juce::jmax(fullExtent,
                    (double)clip->getEndPosition() + sampleRate_ * 0.5);
        viewMaxEnd_ = fullExtent;
        if (resetViewport)
        {
            viewStart_ = 0.0;
            viewEnd_ = fullExtent;
            scrollY_ = 0;
        }
        else
        {
            // Promoting or renaming a take must not destroy the current
            // zoom/scroll position just as the user checks the comp boundary.
            const double span = juce::jlimit(1.0, viewMaxEnd_, viewEnd_ - viewStart_);
            viewStart_ = juce::jlimit(0.0, juce::jmax(0.0, viewMaxEnd_ - span), viewStart_);
            viewEnd_ = viewStart_ + span;
        }
    }
    juce::Rectangle<int> getTimelineBounds(int y) const
    {
        const int h = inlineMode_ ? inlineTakeHeight_ : 66;
        return { 161, y + 5, juce::jmax(40, getWidth() - 222),
                 juce::jmax(20, h - 14) };
    }
    juce::Rectangle<int> getArrowBounds(int y) const
    {
        const int h = inlineMode_ ? inlineTakeHeight_ : 66;
        return { getWidth() - 49, y + juce::jmax(0, (h - 30) / 2), 34, 30 };
    }
    float xForSample(double sample) const
    {
        return (float)(161.0 + (sample - viewStart_) /
            juce::jmax(1.0, viewEnd_ - viewStart_) * (double)juce::jmax(40, getWidth() - 222));
    }
    int64_t sampleForX(float x) const
    {
        const auto region = getTimelineBounds(0);
        const double fraction = juce::jlimit(0.0, 1.0,
            (double)(x - region.getX()) / juce::jmax(1, region.getWidth()));
        return (int64_t)std::llround(viewStart_ + (viewEnd_ - viewStart_) * fraction);
    }
    void drawCachedWaveform(juce::Graphics& g,const AudioClip& clip,
        double left,double right,int top,int height) const
    {
        const auto audio=audioFiles_.getCachedAudioSnapshot(clip.getID());
        if (!audio || right<=left) return;
        const auto& low=audio->getRawMinRef();
        const auto& high=audio->getRawMaxRef();
        const int count=static_cast<int>(std::min(low.size(),high.size()));
        const int total=audio->getBufferRef().getNumSamples();
        if (count<=0 || total<=0) return; // Loading/absent audio is also absent in the arranger.
        const auto bounds=SoundEngine::ApexSourceReadContractCore::makeSourceBounds(
            clip.getSourceOffset(),clip.getSourceStartSample(),clip.getSourceEndSample(),total);
        if (!bounds.valid || !std::isfinite(audio->sampleRate) || audio->sampleRate<=0) return;
        const double used=std::min(static_cast<double>(bounds.sourceEndBound-bounds.sourceStartBound),
            static_cast<double>(clip.getLength())*audio->sampleRate/sampleRate_);
        if (!std::isfinite(used) || used<=0) return;
        const double first=clip.isReversed()?bounds.sourceEndBound-used:bounds.sourceStartBound;
        const double last=clip.isReversed()?bounds.sourceEndBound:bounds.sourceStartBound+used;
        const auto dirty=g.getClipBounds();
        const int begin=std::max(dirty.getX(),static_cast<int>(std::max(left,static_cast<double>(dirty.getX()))));
        const int end=std::min(dirty.getRight(),static_cast<int>(std::min(right,static_cast<double>(dirty.getRight()))));
        const double width=right-left;
        if (end<=begin) return;
        const auto& pcm=audio->getBufferRef();
        const auto detail=PlaylistWaveformGeometryCore::Detail::borrow(
            pcm.getArrayOfReadPointers(),pcm.getNumChannels(),total,first,last,used/width,double(total)/count);
        const auto length=clip.getProcessedTimelineLength();
        const float centre=top+height*0.5f, half=height*0.42f;
        juce::RectangleList<float> columns;
        columns.ensureStorageAllocated(end-begin);
        bool havePrev=false;
        float prevTop=0, prevBottom=0;
        for (int x=begin-(detail?1:0);x<end;++x)
        {
            const auto range=PlaylistWaveformGeometryCore::sourceWindow(
                (x-left)/width,(x+1.0-left)/width,first,last,clip.isReversed());
            if (!range.valid) continue;
            float minimum, maximum;
            if (detail)
                detail.read(range.first,range.last,minimum,maximum);
            else
            {
                const int a=std::clamp(static_cast<int>(std::floor(range.first*count/total)),0,count-1);
                const int b=std::clamp(static_cast<int>(std::ceil(range.last*count/total))-1,a,count-1);
                minimum=low[static_cast<size_t>(a)];
                maximum=high[static_cast<size_t>(a)];
                for (int k=a+1;k<=b;++k)
                { minimum=std::min(minimum,low[static_cast<size_t>(k)]); maximum=std::max(maximum,high[static_cast<size_t>(k)]); }
            }
            const float gain=clip.getGain()*PlaylistWaveformGeometryCore::fadeGain(
                (x+0.5-left)/width*length,length,clip.getFadeInLength(),clip.getFadeOutLength(),
                clip.getFadeInCurve(),clip.getFadeOutCurve());
            const float upper=centre-std::clamp(maximum*gain,-1.0f,1.0f)*half;
            const float lower=centre-std::clamp(minimum*gain,-1.0f,1.0f)*half;
            const float y1=havePrev?std::min(upper,prevBottom):upper;
            const float y2=havePrev?std::max(lower,prevTop):lower;
            prevTop=upper;
            prevBottom=lower;
            havePrev=bool(detail);
            if (x>=begin)
                columns.addWithoutMerging({static_cast<float>(x),std::min(y1,y2),1.0f,std::max(1.0f,std::abs(y2-y1))});
        }
        g.setColour(juce::Colour(0xff99e8ff).withAlpha(clip.isMuted()?0.35f:0.85f));
        g.fillRectList(columns);
    }
    void reportError(const juce::String& message)
    {
        if (onError) onError(message);
        else juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,"Playlists",message);
    }
    bool structureAllowed() const
    {
        return (!canModify || canModify()) && (!canEditStructure || canEditStructure());
    }
    bool modificationAllowed(bool structural=false)
    {
        if ((!canModify || canModify()) && (!structural || !canEditStructure || canEditStructure())) return true;
        reportError(structural ? "Stop playback, recording or export before editing playlists."
                               : "Stop recording or exporting before changing playlists.");
        return false;
    }
    void notifyMutation()
    {
        TrackPlaylistCompCore::publishPlaybackVisibility(tracks_, clips_);
        ++contextGeneration_;
        if(auto* track=tracks_.getTrack(trackId_))
        {
            batch_.prune(eligibleBatchLanes(*track));
            if(!visiblePlaylistIds(*track).contains(selectedPlaylist_))
            {
                selectedPlaylist_.clear();
                selectionStart_=selectionEnd_=-1;
                selectionDragging_=false;
            }
        }
        else
        {
            batch_.clear();
            selectedPlaylist_.clear();
            selectionStart_=selectionEnd_=-1;
            selectionDragging_=false;
        }
        recalculateView(false);
        if (onChanged) onChanged();
        repaint();
    }
    void createNew(bool duplicate)
    {
        auto* track = tracks_.getTrack(trackId_);
        if (!track || !modificationAllowed(true)) return;
        const auto previous = track->getMainPlaylistId();
        if (!onCreateChecked || !onCreateChecked(trackId_,duplicate?previous:juce::String()))
        { reportError("The playlist could not be created. Check the project and source audio."); return; }
        selectedPlaylist_ = previous;
        selectionStart_ = selectionEnd_ = -1;
        notifyMutation();
    }
    void promote()
    {
        auto* track = tracks_.getTrack(trackId_);
        if (!track || !modificationAllowed(true)
            || !canPromoteForLane(trackId_,selectedPlaylist_)) return;
        if (onPromoteChecked && onPromoteChecked(trackId_,selectedPlaylist_,
            track->getTargetPlaylistId(),selectionStart_,selectionEnd_))
            notifyMutation();
        else reportError("This phrase could not be copied safely. Check source audio, locks and processing.");
    }
    // Explicit cursor command for mouse and touch; no destructive action
    // occurs from a plain tap or a drag. Header navigation retains its slots.
    bool splitSelectedClipAtCursor()
    {
        auto* track=tracks_.getTrack(trackId_);
        if (!track || !modificationAllowed(true) || selectionDragging_
            || batch_.mode || !batch_.ids.isEmpty() || selectedPlaylist_.isEmpty()
            || selectedPlaylist_==track->getMainPlaylistId()
            || !visiblePlaylistIds(*track).contains(selectedPlaylist_)
            || selectionStart_<0 || selectionEnd_!=selectionStart_) return false;
        if (!onSplitChecked || !onSplitChecked(trackId_,selectedPlaylist_,selectionStart_))
        {reportError("Cannot safely split this alternate clip at the cursor.");return false;}
        notifyMutation();
        return true;
    }
    void movePhrase()
    {
        auto* track=tracks_.getTrack(trackId_);
        if (!track || !modificationAllowed(true)
            || !canPromoteForLane(trackId_,selectedPlaylist_)) return;
        if (onMoveChecked && onMoveChecked(trackId_,selectedPlaylist_,
            track->getTargetPlaylistId(),selectionStart_,selectionEnd_)) notifyMutation();
        else reportError("This phrase could not be moved safely. Check source audio, locks and processing.");
    }
    void transferToNew(bool duplicate,bool move)
    {
        auto* track=tracks_.getTrack(trackId_);
        if (!track || !modificationAllowed(true) || !hasPhraseForLane(trackId_,selectedPlaylist_)) return;
        if (onTransferToNewChecked && onTransferToNewChecked(trackId_,selectedPlaylist_,
            track->getTargetPlaylistId(),selectionStart_,selectionEnd_,duplicate,move)) notifyMutation();
        else reportError("The phrase and destination playlist could not be created safely. Check source audio, locks and processing.");
    }
    void openPlaylistMenu(const juce::String& id, juce::Point<int> anchor)
    {
        auto* track = tracks_.getTrack(trackId_);
        if (!track || !visiblePlaylistIds(*track).contains(id)) return;
        juce::PopupMenu menu;
        // PopupMenu callbacks run asynchronously, and the user can close the
        // project (destroying the panel) while a menu is still open.
        juce::Component::SafePointer<TrackPlaylistPanel> weakThis(this);
        // Bind asynchronous menu actions to the originating view and track.
        // A newer wheel, project/view switch or deleted lane invalidates them.
        const auto originTrack = trackId_;
        const auto generation = ++contextGeneration_;
        const auto manifestAtOpen=track->getPlaylistState();
        const auto auditionAtOpen=track->getAuditionPlaylistId();
        const auto validContext = [weakThis, originTrack, generation, id, manifestAtOpen, auditionAtOpen]() -> Track*
        {
            if (!weakThis || weakThis->contextGeneration_ != generation
                || weakThis->trackId_ != originTrack) return nullptr;
            auto* t = weakThis->tracks_.getTrack(originTrack);
            if (!t || !t->getPlaylistState().isEquivalentTo(manifestAtOpen)
                || t->getAuditionPlaylistId()!=auditionAtOpen) return nullptr;
            return weakThis->visiblePlaylistIds(*t).contains(id) ? t : nullptr;
        };
        const auto selectedAtOpen = selectedPlaylist_;
        const auto startAtOpen = selectionStart_;
        const auto endAtOpen = selectionEnd_;
        const auto targetAtOpen = track->getTargetPlaylistId();
        const bool isMain = id == track->getMainPlaylistId();
        const bool isTarget = id == targetAtOpen;
        const bool isAuditioned = id == track->getAuditionPlaylistId();
        const bool canEdit = !canModify || canModify();
        const bool canStructure=structureAllowed();
        const bool batchEligible = isBatchEligible(*track,id);
        // Fixed order: seven primary slots, then seven management slots.
        // Keep unavailable actions disabled rather than remove them; changing
        // a lane's role must never relocate a learned directional gesture.
        menu.addItem("Show as Main", canEdit && (!isMain || track->getAuditionPlaylistId().isNotEmpty()), isMain,
                     [weakThis, id, validContext]
        {
            if (auto* t = validContext())
                if (weakThis->modificationAllowed() && t->showPlaylistAsMain(id))
                    weakThis->notifyMutation();
        });
        menu.addItem("Set as Comp Target", canEdit && !isTarget, isTarget, [weakThis, id, validContext]
        {
            if (auto* t = validContext())
                if (weakThis->modificationAllowed() && t->setTargetPlaylist(id))
                    weakThis->notifyMutation();
        });
        menu.addItem(isAuditioned ? "Stop Audition" : "Solo / Audition", canEdit, isAuditioned,
                     [weakThis, id, validContext, isAuditioned]
        {
            if (auto* t = validContext())
            {
                // Do not toggle a newly changed audition state by mistake.
                if ((t->getAuditionPlaylistId() == id) != isAuditioned) return;
                if (weakThis->modificationAllowed() && t->soloPlaylistLane(id)) weakThis->notifyMutation();
            }
        });
        menu.addSeparator();
        menu.addItem("Rename Playlist...",canStructure,false,[weakThis,validContext,id]
        {
            auto* t=validContext();
            if(!t || !weakThis->modificationAllowed(true)) return;
            juce::String name;
            for(const auto& p:t->getPlaylists()) if(p.id==id) name=p.name;
            auto* dialog=new juce::AlertWindow("Rename Playlist","Enter a name for this take.",juce::MessageBoxIconType::NoIcon);
            dialog->addTextEditor("name",name,"Name");
            dialog->addButton("Rename",1,juce::KeyPress(juce::KeyPress::returnKey));
            dialog->addButton("Cancel",0,juce::KeyPress(juce::KeyPress::escapeKey));
            dialog->enterModalState(true,juce::ModalCallbackFunction::create([weakThis,validContext,id,dialog,name](int result)
            {
                // Read the editor before scheduling destruction; modal
                // auto-deletion can otherwise invalidate the callback target.
                const auto next=result==1 ? dialog->getTextEditorContents("name").trim() : juce::String();
                if(auto* editor=dialog->getTextEditor("name"))
                {
                    editor->setWantsKeyboardFocus(false);
                    editor->giveAwayKeyboardFocus();
                }
                dialog->giveAwayKeyboardFocus();
                juce::Component::SafePointer<juce::AlertWindow> safeDialog(dialog);
                juce::MessageManager::callAsync([safeDialog]() mutable
                { if(safeDialog) delete safeDialog.getComponent(); });
                auto* current=validContext();
                if(next.isEmpty() || !current || !weakThis->modificationAllowed(true) || !weakThis->onEditChecked) return;
                for(const auto& p:current->getPlaylists())
                    if(p.id==id && p.name==name)
                    {
                        if(weakThis->onEditChecked(weakThis->trackId_,{id},next))
                            weakThis->notifyMutation();
                        else weakThis->reportError("The playlist could not be renamed. Check for a duplicate name or a changed project.");
                        break;
                    }
            }),false);
        });
        menu.addItem("Promote Highlight to Target", canStructure && canPromoteForLane(trackId_,id),
            false, [weakThis, validContext, selectedAtOpen, startAtOpen, endAtOpen, targetAtOpen]
            {
                if (auto* t = validContext())
                    if (selectedAtOpen.isNotEmpty() && startAtOpen >= 0 && endAtOpen > startAtOpen
                        && weakThis->selectedPlaylist_ == selectedAtOpen
                        && weakThis->selectionStart_ == startAtOpen
                        && weakThis->selectionEnd_ == endAtOpen
                        && t->getTargetPlaylistId() == targetAtOpen)
                        weakThis->promote();
            });
        menu.addItem("New Playlist", canStructure, false, [weakThis, validContext]
        {
            if (validContext()) weakThis->createNew(false);
        });
        menu.addItem("Duplicate This Playlist", canStructure && !isMain, false,[weakThis,validContext,id]
            {
                if(validContext() && weakThis->modificationAllowed(true) && weakThis->onCreateChecked
                    && weakThis->onCreateChecked(weakThis->trackId_,id))
                {
                    weakThis->selectedPlaylist_=id;
                    weakThis->selectionStart_=weakThis->selectionEnd_=-1;
                    weakThis->notifyMutation();
                }
                else if(validContext()) weakThis->reportError("The playlist could not be duplicated. Check playback, locks and source audio.");
            });
        menu.addSeparator();
        menu.addItem("Delete Playlist", canStructure && batchEligible && auditionAtOpen.isEmpty(), false,
                [weakThis,validContext,id]
            {
                if(validContext()) weakThis->confirmBatchRemoval({id});
            });
        menu.addItem(batch_.ids.contains(id)?"Deselect Take":"Select Take for Batch",batchEligible,false,
                [weakThis,validContext,id]
            {
                if(auto* t=validContext())
                {
                    weakThis->clearPhraseForBatch();
                    weakThis->batch_.mode=true;
                    weakThis->batch_.toggle(id,weakThis->eligibleBatchLanes(*t),false);
                    ++weakThis->contextGeneration_;
                    if(weakThis->onSelectionChanged) weakThis->onSelectionChanged();
                    weakThis->repaint();
                }
            });
        auto selectedBatch=batch_;
        selectedBatch.prune(eligibleBatchLanes(*track));
        menu.addItem("Delete Selected ("+juce::String(selectedBatch.ids.size())+")",
                canStructure && !selectedBatch.ids.isEmpty() && auditionAtOpen.isEmpty(),false,[weakThis,validContext,selectedBatch]
            {
                if(validContext() && weakThis->batch_.ids==selectedBatch.ids)
                    weakThis->confirmBatchRemoval(selectedBatch.ids);
            });
        menu.addItem("Exit Batch Selection",batch_.mode || !batch_.ids.isEmpty(),false,[weakThis,validContext]
            {
                if(validContext())
                {
                    weakThis->batch_.clear();
                    ++weakThis->contextGeneration_;
                    if(weakThis->onSelectionChanged) weakThis->onSelectionChanged();
                    weakThis->repaint();
                }
            });
        juce::PopupMenu navigation;
        const auto visible=visiblePlaylistIds(*track);
        const auto index=visible.indexOf(id);
        navigation.addItem("Previous Take",index>0,false,[weakThis,validContext,id]
        {
            if(validContext())
            {
                weakThis->selectFromTrackHeader(weakThis->trackId_,id,{});
                weakThis->navigateTake(-1);
            }
        });
        navigation.addItem("Next Take",index>=0 && index+1<visible.size(),false,[weakThis,validContext,id]
        {
            if(validContext())
            {
                weakThis->selectFromTrackHeader(weakThis->trackId_,id,{});
                weakThis->navigateTake(1);
            }
        });
        navigation.addSeparator();
        navigation.addItem("Split Clip at Cursor",canStructure && onSplitChecked
                && !isMain && selectedAtOpen==id && startAtOpen>=0 && startAtOpen==endAtOpen
                && auditionAtOpen.isEmpty(),false,
            [weakThis,validContext,selectedAtOpen,startAtOpen,endAtOpen]
        {
            if (validContext() && weakThis->selectedPlaylist_==selectedAtOpen
                && weakThis->selectionStart_==startAtOpen && weakThis->selectionEnd_==endAtOpen)
                weakThis->splitSelectedClipAtCursor();
        });
        navigation.addItem("Arm Touch Move (next drag)",canStructure && onTimelineMoveChecked
                && !isMain && auditionAtOpen.isEmpty() && !batch_.mode && batch_.ids.isEmpty(),false,
            [weakThis,validContext,id]
        {
            if (validContext() && weakThis->structureAllowed())
            {
                weakThis->touchMoveArmedLane_=id;
                weakThis->touchTrimArmed_=false;
                weakThis->touchMoveArmedGeneration_=weakThis->contextGeneration_;
                weakThis->repaint();
            }
        });
        navigation.addItem("Arm Touch Trim (next edge drag)",canStructure && onTrimChecked
                && !isMain && auditionAtOpen.isEmpty() && !batch_.mode && batch_.ids.isEmpty(),false,
            [weakThis,validContext,id]
        {
            if (validContext() && weakThis->structureAllowed())
            {
                weakThis->touchMoveArmedLane_=id;
                weakThis->touchTrimArmed_=true;
                weakThis->touchMoveArmedGeneration_=weakThis->contextGeneration_;
                weakThis->repaint();
            }
        });
        navigation.addItem("Trim Clip to Highlight",canStructure && onTrimChecked
                && !isMain && hasPhraseForLane(trackId_,id) && auditionAtOpen.isEmpty(),false,
            [weakThis,validContext,selectedAtOpen,startAtOpen,endAtOpen]
        {
            if (validContext() && weakThis->selectedPlaylist_==selectedAtOpen
                && weakThis->selectionStart_==startAtOpen && weakThis->selectionEnd_==endAtOpen)
                weakThis->trimSelectedClipToHighlight();
        });
        navigation.addItem("Move Highlight to Target",canStructure && canPromoteForLane(trackId_,id),false,
            [weakThis,validContext,selectedAtOpen,startAtOpen,endAtOpen,targetAtOpen]
        {
            auto* t=validContext();
            if (t && weakThis->selectedPlaylist_==selectedAtOpen
                && weakThis->selectionStart_==startAtOpen && weakThis->selectionEnd_==endAtOpen
                && t->getTargetPlaylistId()==targetAtOpen) weakThis->movePhrase();
        });
        for (bool duplicate:{false,true}) for(bool move:{false,true})
            navigation.addItem(juce::String(move?"Move Highlight to ":"Copy Highlight to ")
                +(duplicate?"Duplicate Target":"New Playlist"),canStructure && hasPhraseForLane(trackId_,id),false,
                [weakThis,validContext,selectedAtOpen,startAtOpen,endAtOpen,targetAtOpen,duplicate,move]
            {
                auto* t=validContext();
                if (t && weakThis->selectedPlaylist_==selectedAtOpen
                    && weakThis->selectionStart_==startAtOpen && weakThis->selectionEnd_==endAtOpen
                    && t->getTargetPlaylistId()==targetAtOpen) weakThis->transferToNew(duplicate,move);
            });
        // Append inside this submenu to preserve the fourteen radial slots.
        navigation.addItem("Quick Swipe to Comp", true, quickSwipe_, [weakThis, validContext]
        {
            if (!validContext() || weakThis->selectionDragging_ || weakThis->moveDrag_.active) return;
            weakThis->swipe_.cancel();
            weakThis->quickSwipe_ = !weakThis->quickSwipe_;
            weakThis->repaint();
        });
        menu.addSubMenu("Navigate / Transfer",navigation,!batch_.mode && batch_.ids.isEmpty());
        const auto mainAtOpen = track->getMainPlaylistId();
        menu.addItem("Duplicate Main", canStructure, false, [weakThis, validContext, mainAtOpen]
        {
            if (auto* t = validContext())
                if (t->getMainPlaylistId() == mainAtOpen)
                    weakThis->createNew(true);
        });
        menu.addItem("Hide Playlists",inlineMode_,false,[weakThis,validContext]
            {
                if(validContext() && weakThis->onClose) weakThis->onClose();
            });
        // Check the actual menu, not just a separate test fixture.
        int directionalActions=0;
        juce::PopupMenu::MenuItemIterator entries(menu);
        while(entries.next())
        {
            const auto& item=entries.getItem();
            if(!item.isSeparator && !item.isSectionHeader
                && (item.subMenu!=nullptr || item.action!=nullptr || item.itemID!=0))
                ++directionalActions;
        }
        jassert(directionalActions==14);
        juce::ignoreUnused(directionalActions);
        juce::String laneTitle="Playlists";
        for(const auto& lane:track->getPlaylists())
            if(lane.id==id) {laneTitle=lane.name;break;}
        ApexRadialContextMenu::show(std::move(menu), this,
            anchor,
            [weakThis](int) { juce::ignoreUnused(weakThis); },laneTitle);
    }

    struct TimelineMoveDrag
    {
        bool active=false,direct=false;
        ClipID id;juce::String lane,previewLane;
        int64_t start=0,length=0,anchor=0,preview=-1,extendLeft=0,extendRight=0;
        int pointer=0,width=0,edge=0;
        double viewStart=0,viewEnd=0;
        uint64_t generation=0;
        juce::ValueTree state,manifest;
    } moveDrag_;
    bool timelineMoveContextValid() const
    {
        const auto* track=tracks_.getTrack(trackId_);
        const auto* clip=clips_.getClip(moveDrag_.id);
        return moveDrag_.active && isVisible() && moveDrag_.generation==contextGeneration_
            && moveDrag_.width==getWidth() && moveDrag_.viewStart==viewStart_ && moveDrag_.viewEnd==viewEnd_
            && structureAllowed() && track && track->getMainPlaylistId()!=moveDrag_.lane
            && track->getAuditionPlaylistId().isEmpty()
            && track->getPlaylistState().isEquivalentTo(moveDrag_.manifest)
            && clip && clip->getState().isEquivalentTo(moveDrag_.state);
    }
    bool timelineDropLaneAllowed(const juce::String& lane) const
    {
        if(lane==moveDrag_.lane)return true;
        const auto* track=tracks_.getTrack(trackId_);
        return moveDrag_.edge==0 && onCrossLaneMoveChecked && track
            && lane!=track->getMainPlaylistId() && visiblePlaylistIds(*track).contains(lane);
    }
    std::pair<int64_t,int64_t> timelineEditBounds(int64_t position) const
    {
        if(moveDrag_.edge<0)return {position,moveDrag_.start+moveDrag_.length};
        if(moveDrag_.edge>0)return {moveDrag_.start,position};
        return {position,position+moveDrag_.length};
    }
    int64_t timelineMoveDestination(int64_t sample) const
    {
        const auto original=moveDrag_.edge>0?moveDrag_.start+moveDrag_.length:moveDrag_.start;
        const auto offset=moveDrag_.anchor-original;
        // Right-edge grabs can have a negative offset; guard addition first.
        if(offset<0 && sample>std::numeric_limits<int64_t>::max()+offset)return -1;
        const auto raw=juce::jmax<int64_t>(0,sample-offset);
        const auto result=raw==original?raw:(onSnapTimelineMove?onSnapTimelineMove(original,raw):raw);
        if(result<0)return -1;
        if(moveDrag_.edge<0)return juce::jlimit(moveDrag_.start-moveDrag_.extendLeft,
            moveDrag_.start+moveDrag_.length-1,result);
        if(moveDrag_.edge>0)return juce::jlimit(moveDrag_.start+1,
            moveDrag_.start+moveDrag_.length+moveDrag_.extendRight,result);
        return result>std::numeric_limits<int64_t>::max()-moveDrag_.length?-1:result;
    }
    void beginTimelineMove(const juce::String& lane,int64_t sample,int pointer,bool direct=false,bool trim=false)
    {
        auto* track=tracks_.getTrack(trackId_);
        if(!track || (trim?!onTrimChecked:!onTimelineMoveChecked) || !structureAllowed()
            || lane==track->getMainPlaylistId() || track->getAuditionPlaylistId().isNotEmpty()
            || !selectWholeClipAtSample(lane,sample)) return;
        int edge=0;
        if(trim)
        {
            if(selectionEnd_-selectionStart_<=1)return;
            const auto x=xForSample(static_cast<double>(sample));
            const auto left=std::abs(x-xForSample(static_cast<double>(selectionStart_)));
            const auto right=std::abs(x-xForSample(static_cast<double>(selectionEnd_)));
            if(std::min(left,right)>(direct?18.f:10.f) || left==right)return;
            edge=left<right?-1:1;
        }
        for(auto* item:clips_.getClipsOnTrack(trackId_))
        {
            if(!item || item->getPlaylistId()!=lane || item->getStartPosition()!=selectionStart_)continue;
            auto* audio=dynamic_cast<AudioClip*>(item);
            if(!audio || audio->getProcessedTimelineLength()!=selectionEnd_-selectionStart_)continue;
            moveDrag_.active=true;moveDrag_.direct=direct;moveDrag_.id=item->getID();moveDrag_.lane=lane;moveDrag_.previewLane=lane;
            moveDrag_.start=selectionStart_;moveDrag_.length=selectionEnd_-selectionStart_;
            moveDrag_.edge=edge;
            moveDrag_.extendLeft=moveDrag_.extendRight=0;
            if(edge!=0)
            {
                const auto cache=audioFiles_.getCachedAudioSnapshot(audio->getID());
                const double ratio=cache && sampleRate_>0.0?cache->sampleRate/sampleRate_:0.0;
                const auto first=audio->getSourceStartSample(),last=audio->getSourceEndSample();
                const int64_t total=cache?cache->getBufferRef().getNumSamples():0;
                if(std::isfinite(ratio) && ratio>=1.0 && ratio<=16.0 && std::floor(ratio)==ratio
                    && first>=0 && first==audio->getSourceOffset() && last>first && last<=total
                    && audio->getTimeStretch()==1.0f && audio->getPitch()==0.0f
                    && audio->getFineTuneCents()==0.0f && audio->getFormantSemitones()==0.0f
                    && !audio->getPreserveFormants() && !audio->isPeakNormalizeActive()
                    && !cache->hasReversibleNormalization()
                    && audio->getTimePitchMode()!=TimePitchModeIds::Resample)
                {
                    const auto step=static_cast<int64_t>(ratio);
                    if(audio->getLength()<=(last-first)/step && audio->getLength()*step==last-first)
                    {
                        const auto low=first/step,high=(total-last)/step;
                        if(audio->getFadeInLength()==0)
                            moveDrag_.extendLeft=std::min(moveDrag_.start,audio->isReversed()?high:low);
                        if(audio->getFadeOutLength()==0)
                            moveDrag_.extendRight=std::min(std::numeric_limits<int64_t>::max()-selectionEnd_,
                                audio->isReversed()?low:high);
                    }
                }
            }
            moveDrag_.anchor=sample;moveDrag_.preview=edge>0?selectionEnd_:selectionStart_;moveDrag_.pointer=pointer;
            moveDrag_.width=getWidth();moveDrag_.viewStart=viewStart_;moveDrag_.viewEnd=viewEnd_;
            moveDrag_.generation=contextGeneration_;moveDrag_.state=item->getState().createCopy();
            moveDrag_.manifest=track->getPlaylistState().createCopy();repaint();return;
        }
    }

    TrackManager& tracks_;
    ClipManager& clips_;
    AudioFileManager& audioFiles_;
    TrackID trackId_;
    uint64_t contextGeneration_ = 0;
    double sampleRate_ = 44100.0, viewStart_ = 0.0, viewEnd_ = 44100.0 * 12.0;
    double viewMaxEnd_ = 44100.0 * 12.0;
    juce::String selectedPlaylist_;
    TrackPlaylistBatchSelection batch_;
    int64_t selectionStart_ = -1, selectionEnd_ = -1, dragAnchor_ = -1;
    bool quickSwipe_ = false;
    QuickSwipeGesture swipe_;
    juce::String swipeSource_, swipeTarget_;
    TrackPlaylistTouchTap touchTap_;
    juce::String touchMoveArmedLane_;
    bool touchTrimArmed_=false;
    uint64_t touchMoveArmedGeneration_=0;
    uint64_t touchGeneration_=0;
    int touchControl_=0;
    juce::Point<int> touchLastScreen_;
    bool selectionDragging_ = false;
    bool followingArrangement_ = false;
    bool inlineMode_ = false;
    int inlineTakeHeight_ = 66;
    int scrollY_ = 0;
    juce::Point<int> scrollLimits() const
    {
        if (inlineMode_) return getTimelineScrollLimits ? getTimelineScrollLimits() : juce::Point<int>();
        if (auto* track = tracks_.getTrack(trackId_))
            return { scrollY_, juce::jmax(0, (int)track->getPlaylists().size()*66 - (getHeight()-105)) };
        return {};
    }
    TouchGlide glide_ { *this, [this](double now)
    {
        if (touchGeneration_ != contextGeneration_ || moveDrag_.active || selectionDragging_)
            return glide_.stop();
        const auto limits = scrollLimits();
        const int next = juce::roundToInt(glide_.y.advance(limits.x, 0, limits.y, now));
        if (next == limits.x) return;
        if (inlineMode_)
        {
            if (onTimelineVerticalScroll) onTimelineVerticalScroll((limits.x - next) / 120.f);
        }
        else { scrollY_ = next; repaint(); }
    } };
    juce::TextButton newButton_, duplicateButton_, closeButton_;
    juce::TextEditor renameEditor_;
    juce::String renamePlaylistId_,renameOriginalName_,renameAudition_;
    juce::ValueTree renameManifest_;
};
} // namespace DAW
