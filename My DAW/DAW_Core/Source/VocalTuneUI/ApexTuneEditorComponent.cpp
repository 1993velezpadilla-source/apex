// =============================================================================
//  ApexTuneEditorComponent.cpp
//  Lays out the three child components, wires toolbar callbacks to clipState
//  mutations, and forwards modifications upward.
//
//  Drop-in: Source/VocalTuneUI/ApexTuneEditorComponent.cpp
// =============================================================================

#include "ApexTuneEditorComponent.h"
#include "ApexTuneColors.h"
// Windows RPC headers can define "small" as char before the arranger theme is included.
#ifdef small
 #undef small
#endif
#include "../UICore/ApexRadialContextMenu.h"
#include "../VocalTuneCore/ApexScaleSnapCore.h"

namespace apex { namespace vocaltune {

namespace
{
    using Tool = ApexTunePitchTraceComponent::Tool;
    Tool lastEditingTool = Tool::pitch; // Editors and gestures are owned by the message thread.
    struct ToolInfo { Tool tool; int id; const char* label; };
    constexpr ToolInfo vocalTools[] = {{Tool::pitch,2,"Pitch"}, {Tool::contour,12,"Curve"},
        {Tool::modulation,3,"Vibrato"}, {Tool::drift,4,"Drift"}, {Tool::cut,5,"Cut"}};

    juce::Path toolGlyph(Tool tool)
    {
        juce::Path p;
        if (tool == Tool::pitch)
        {
            p.startNewSubPath(10,2); p.lineTo(10,18);
            p.startNewSubPath(5,7); p.lineTo(10,2); p.lineTo(15,7);
            p.startNewSubPath(5,13); p.lineTo(10,18); p.lineTo(15,13);
        }
        else if (tool == Tool::cut)
        {
            p.addEllipse(2,12,5,5); p.addEllipse(12,12,5,5);
            p.startNewSubPath(6,13); p.lineTo(16,2);
            p.startNewSubPath(13,13); p.lineTo(3,2);
        }
        else if (tool == Tool::modulation)
        {
            p.startNewSubPath(1,10); p.cubicTo(4,-3,5,-3,8,10);
            p.cubicTo(11,23,12,23,15,10); p.quadraticTo(17,2,19,8);
        }
        else if (tool == Tool::drift)
        {
            p.startNewSubPath(1,15); p.cubicTo(7,15,11,5,19,5);
            p.startNewSubPath(14,2); p.lineTo(19,5); p.lineTo(15,10);
        }
        else
        {
            p.startNewSubPath(1,16); p.cubicTo(8,16,8,4,18,4); p.addEllipse(8,8,4,4);
        }
        juce::Path ink;
        juce::PathStrokeType(1.7f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded).createStrokedPath(ink,p);
        return ink;
    }
    void addTool(juce::PopupMenu& menu, const ToolInfo& info, Tool active)
    {
        auto icon = std::make_unique<juce::DrawablePath>();
        icon->setPath(toolGlyph(info.tool));
        icon->setFill(juce::FillType(juce::Colour(0xffffb8e0)));
        juce::PopupMenu::Item item(info.label);
        item.itemID = info.id;
        item.isTicked = info.tool == active;
        item.image = std::move(icon);
        menu.addItem(std::move(item));
    }
    constexpr int kToolbarHeight = 112;
    constexpr int kPianoWidth    = 80;
}

// -----------------------------------------------------------------------------
ApexTuneEditorComponent::ApexTuneEditorComponent()
{
    setWantsKeyboardFocus (true);
    toolbar_    = std::make_unique<ApexTuneToolBarComponent>();
    pianoGrid_  = std::make_unique<ApexTunePianoGridComponent>();
    pitchTrace_ = std::make_unique<ApexTunePitchTraceComponent>();

    addAndMakeVisible (*toolbar_);
    addAndMakeVisible (*pianoGrid_);
    addAndMakeVisible (*pitchTrace_);

    setLookAndFeel(&skin_);
    for (juce::Button* button : std::array<juce::Button*, 14>{&tools_, &all_, &loop_, &select_, &undo_, &zoomOut_, &zoomIn_,
            &pitchOut_, &pitchIn_, &start_, &play_, &stop_, &controls_, &done_})
        addAndMakeVisible(*button);
    tools_.onClick = [this] { showTools(); };
    select_.onClick = [this] { toggleBox(); };
    all_.onClick = [this] {
        if (pitchTrace_->allVoicedNotesSelected()) pitchTrace_->clearSelectedNotes();
        else pitchTrace_->selectAllNotes();
    };
    loop_.onClick = [this] { pitchTrace_->toggleLoop(); };
    all_.setTitle("Select all notes");
    select_.setTitle("Box selection");
    select_.setTooltip("Drag a box to select notes. Switch off to pan the background.");
    loop_.setTooltip("Loop selected notes, or drag a range on the time ruler.");
    pitchTrace_->onSeek = [this](int64_t sample) { if (onSeek) onSeek(sample); };
    pitchTrace_->onLoop = [this](auto range) { if (onLoop) onLoop(range); };
    pitchTrace_->onNoteOptions = [this](auto at) { showNoteOptions(at); };
    setTool(lastEditingTool);
    undo_.onClick = [this] { undo(); };
    zoomOut_.setTitle("Zoom out in time");
    zoomIn_.setTitle("Zoom in on time");
    pitchOut_.setTitle("Zoom out in pitch");
    pitchIn_.setTitle("Zoom in on pitch");
    start_.setTitle("Return to project start");
    pitchIn_.onClick = [this] { pitchTrace_->zoomPitch(.75f); };
    pitchOut_.onClick = [this] { pitchTrace_->zoomPitch(1.f / .75f); };
    start_.onClick = [this] { if (onReturnToStart) onReturnToStart(); };
    play_.onClick = [this] { if (onPlay) onPlay(); };
    stop_.onClick = [this] { if (onStop) onStop(); };
    pitchTrace_->onAudition = [this](const ApexTuneNote& note, bool restart) { if (onAudition) onAudition(note, restart); };
    zoomIn_.onClick = [this] { pitchTrace_->zoomTime(0.65f); };
    zoomOut_.onClick = [this] { pitchTrace_->zoomTime(1.0f / 0.65f); };
    controls_.setTooltip("Show or hide note controls. Stays open when switching takes.");
    controls_.onClick = [this] { controlsExpanded_ = !controlsExpanded_; resized(); repaint(); };
    done_.onClick = [this] { closeEditor(); };
    pitchTrace_->onMidiRangeChanged = [this](int lo, int hi) { pianoGrid_->setMidiRange(lo, hi); };
    wireToolbar();

    pitchTrace_->onNoteEditStarted = [this]
    {
        beginUndoableChange();
    };

    pitchTrace_->onNoteEdited = [this]
    {
        notifyModified();
    };

    pitchTrace_->onNoteSelected = [this] (int /*idx*/)
    {
        grabKeyboardFocus();
        syncToolbarFromState();
    };

    setSize (960, 480);
    startTimerHz (30);
}

// -----------------------------------------------------------------------------
ApexTuneEditorComponent::~ApexTuneEditorComponent() { setLookAndFeel(nullptr); }

void ApexTuneEditorComponent::TransportButton::paintButton(juce::Graphics& g, bool over, bool down)
{
    const auto centre = getLocalBounds().toFloat().getCentre();
    g.setColour(down ? APEX::SpaceUI::accent() : juce::Colours::white.withAlpha(over || hasKeyboardFocus(false) ? 1.f : .84f));
    const float x = centre.x, y = centre.y;
    if (getButtonText() == "Stop") { g.fillRoundedRectangle(x-6,y-6,12,12,2); return; }
    juce::Path path;
    if (getButtonText() == "Play") path.addTriangle(x-5,y-8,x-5,y+8,x+8,y);
    else { path.addTriangle(x+6,y-7,x+6,y+7,x-4,y); path.addRectangle(x-8,y-7,2,14); }
    g.fillPath(path);
}

void ApexTuneEditorComponent::ToolButton::paintButton(juce::Graphics& g,bool over,bool down)
{
    auto r=getLocalBounds().toFloat().reduced(1,2);
    g.setColour(juce::Colour(over || down ? 0xff493747 : 0xff322632)); g.fillRoundedRectangle(r,8);
    g.setColour(juce::Colour(0xffb8799e)); g.drawRoundedRectangle(r,8.f,1);
    auto icon=r.removeFromLeft(juce::jmin(28.f,r.getWidth()*.42f)).reduced(5);
    auto path=toolGlyph(active);
    g.setColour(juce::Colour(0xffffb8e0)); g.fillPath(path,path.getTransformToScaleToFit(icon,true));
    g.setFont(juce::Font(juce::FontOptions(12.f)));
    g.drawFittedText(getButtonText(),r.toNearestInt().reduced(1),juce::Justification::centred,1);
}

void ApexTuneEditorComponent::ModeButton::paintButton(juce::Graphics& g, bool over, bool down)
{
    if (!getToggleState()) { juce::TextButton::paintButton(g, over, down); return; }
    auto face = getLocalBounds().toFloat().reduced(1, 2);
    const auto accent = juce::Colour(0xffffacd6);
    g.setColour(juce::Colour(down ? 0xff754967 : 0xff57344f));
    g.fillRoundedRectangle(face, 9.f);
    g.setColour(accent);
    g.drawRoundedRectangle(face, 9.f, hasKeyboardFocus(false) ? 2.f : 1.3f);
    g.fillRoundedRectangle(face.getCentreX() - 7, face.getBottom() - 5, 14.f, 2.f, 1.f);
    APEX::SpaceUI::text(g, getButtonText(), getLocalBounds().reduced(3, 0), 12.f,
                        juce::Colours::white, juce::Justification::centred);
}

void ApexTuneEditorComponent::toggleBox()
{
    const bool enabled = !pitchTrace_->boxSelection();
    pitchTrace_->setBoxSelection(enabled);
    select_.setToggleState(enabled,juce::dontSendNotification);
}

void ApexTuneEditorComponent::setTool(Tool mode)
{
    for (const auto& info : vocalTools)
        if (info.tool == mode)
        {
            lastEditingTool = tools_.active = mode;
            tools_.setButtonText(info.label);
            tools_.setTitle(juce::String("Tools: ") + info.label);
            tools_.setTooltip(juce::String("Editing tool: ") + info.label);
            pitchTrace_->setTool(mode);
            if (pitchTrace_->boxSelection()) toggleBox();
            tools_.repaint();
            return;
        }
}

void ApexTuneEditorComponent::closeEditor()
{
    if (onCloseEditor) onCloseEditor();
    else if (auto* dialog = findParentComponentOfClass<juce::DialogWindow>()) dialog->closeButtonPressed();
}

void ApexTuneEditorComponent::restoreRecording()
{
    if (!state_) return;
    beginUndoableChange();
    state_->notes = originalNotes_;
    pitchTrace_->clearSelectedNotes();
    notifyModified(true);
}

void ApexTuneEditorComponent::showTools()
{
    juce::PopupMenu menu, edit;
    for (const auto& info : vocalTools) addTool(menu,info,tools_.active);
    edit.addItem(8,"Flatten selection",pitchTrace_->hasSelectedNotes());
    edit.addItem(9,"Restore selected pitch",pitchTrace_->hasSelectedNotes());
    edit.addItem(6,"Glue selection",pitchTrace_->getSelectedNoteIndices().size() > 1);
    edit.addItem(11,"Redo",!redoStack_.empty());
    edit.addItem(10,"Restore original recording",state_ != nullptr);
    menu.addSubMenu("Edit",edit);
    juce::Component::SafePointer<ApexTuneEditorComponent> self(this);
    DAW::ApexRadialContextMenu::show(std::move(menu),&tools_,tools_.getScreenBounds().getCentre(),
        [self](int action){ if(self) self->applyAction(action); }, "Tools",this);
}

void ApexTuneEditorComponent::showNoteOptions(juce::Point<int> at)
{
    juce::PopupMenu menu;
    for (const auto& info : vocalTools)
        if (info.tool != Tool::cut) addTool(menu,info,tools_.active);
    menu.addItem(13,"Split note");
    menu.addItem(8,"Flatten pitch");
    menu.addItem(9,"Restore pitch");
    juce::Component::SafePointer<ApexTuneEditorComponent> self(this);
    DAW::ApexRadialContextMenu::show(std::move(menu),pitchTrace_.get(),at,
        [self](int action){ if(self) self->applyAction(action); }, "Note",this);
}

void ApexTuneEditorComponent::applyAction(int action)
{
    for (const auto& info : vocalTools)
        if (action == info.id) { setTool(info.tool); return; }
    switch (action)
    {
        case 6: pitchTrace_->mergeSelectedNotes(); break;
        case 13: pitchTrace_->splitSelectedNotes(); break;
        case 8: case 9:
            if (!pitchTrace_->hasSelectedNotes()) break;
            beginUndoableChange();
            applyToTargetNotes([action](ApexTuneNote& n)
            {
                if (action == 9) { n.targetMidi = n.detectedMidi; n.centsOffset = 0; }
                n.pitchAnchors.clear();
                n.correctionAmount = 1;
                n.driftAmount = n.modulationAmount = action == 9 ? 1.f : 0.f;
            });
            notifyModified();
            break;
        case 10: restoreRecording(); break;
        case 11: redo(); break;
        default: break;
    }
}

void ApexTuneEditorComponent::setTransportPositionProvider (std::function<int64_t()> provider)
{
    transportPositionProvider_ = std::move (provider);
}

void ApexTuneEditorComponent::setRenderInProgress (bool inProgress)
{
    if (pitchTrace_ != nullptr)
        pitchTrace_->setRenderInProgress (inProgress);
}

// -----------------------------------------------------------------------------
void ApexTuneEditorComponent::syncLinkedScale()
{
    if (!state_ || !state_->followProjectScale) return;
    state_->scaleRoot = projectRoot_;
    state_->scaleType = projectMode_;
}

void ApexTuneEditorComponent::setProjectKey(const juce::String& key)
{
    ApexScaleSnapCore::parseProjectKey(key,projectRoot_,projectMode_);
    if (!state_ || !state_->followProjectScale) return;
    syncLinkedScale();
    pitchTrace_->setScaleInfo(state_->scaleRoot,state_->scaleType);
    syncToolbarFromState();
    repaint();
    if (onScaleMetadataChanged) onScaleMetadataChanged(false);
}

void ApexTuneEditorComponent::applyScaleReference(bool project, const juce::String& root, const juce::String& type)
{
    if (!state_ || (state_->scaleRoot==root && state_->scaleType==type && state_->followProjectScale==project)) return;
    beginUndoableChange(true);
    state_->followProjectScale=project;
    state_->scaleRoot=root;
    state_->scaleType=type;
    pitchTrace_->setScaleInfo(root,type);
    syncToolbarFromState();
    repaint();
    if (onScaleMetadataChanged) onScaleMetadataChanged(true);
    else if (onStateModified) onStateModified();
}

void ApexTuneEditorComponent::setClipState (ApexTuneClipState* state)
{
    state_ = state;
    if (pitchTrace_ != nullptr) pitchTrace_->setClipState (state);

    if (state_ != nullptr && pitchTrace_ != nullptr)
        pitchTrace_->setScaleInfo (state_->scaleRoot, state_->scaleType);
    if (state_ != nullptr)
    {
        int lo = 127, hi = 0;
        for (const auto& note : state_->notes)
            if (note.voiced && std::isfinite(note.targetMidi))
            {
                lo = std::min(lo, (int) std::floor(note.targetMidi));
                hi = std::max(hi, (int) std::ceil(note.targetMidi));
            }
        if (hi >= lo)
        {
            const int range = juce::jlimit(12, 127, hi - lo + 6);
            lo = juce::jlimit(0, 127 - range, (hi + lo - range) / 2);
            pitchTrace_->setMidiRange(lo, lo + range);
        }
    }
    syncToolbarFromState();

    repaint();
}

// -----------------------------------------------------------------------------
void ApexTuneEditorComponent::setAnalysis (const ApexTuneAnalysis* analysis)
{
    if (pitchTrace_ != nullptr) pitchTrace_->setAnalysis (analysis);
}

void ApexTuneEditorComponent::setSourceAudio (const float* mono, int numSamples, double sampleRate)
{
    if (pitchTrace_ != nullptr) pitchTrace_->setSourceAudio (mono, numSamples, sampleRate);
}

// -----------------------------------------------------------------------------
void ApexTuneEditorComponent::setBypassed (bool b)
{
    if (toolbar_ != nullptr) toolbar_->setBypassed (b);
    if (onSourceStatus) onSourceStatus();
    repaint();
}

bool ApexTuneEditorComponent::isBypassed() const
{
    return (toolbar_ != nullptr) && toolbar_->isBypassed();
}

// -----------------------------------------------------------------------------
void ApexTuneEditorComponent::wireToolbar()
{
    if (toolbar_ == nullptr) return;

    toolbar_->onGestureStarted = [this]
    {
        markGestureUndoStarted();
    };
    toolbar_->onGestureEnded = [this]
    {
        markGestureUndoEnded();
    };

    toolbar_->onPreset = [this] (float correction, float drift, float vibrato)
    {
        if (!state_) return;
        beginUndoableChange();
        applyToTargetNotes([=](ApexTuneNote& n) {
            n.correctionAmount = correction;
            n.driftAmount = drift;
            n.modulationAmount = vibrato;
        });
        syncToolbarFromState();
        notifyModified();
    };

    toolbar_->onCorrectionChanged = [this] (float v)
    {
        if (! toolbarGestureActive_)
            beginUndoableChange();
        applyToTargetNotes ([v] (ApexTuneNote& n) { n.correctionAmount = v; });
        notifyModified();
    };

    toolbar_->onScaleChanged = [this] (juce::String root, juce::String type)
    {
        applyScaleReference(false,root,type);
    };
    toolbar_->onFollowProject = [this]
    {
        applyScaleReference(true,projectRoot_,projectMode_);
    };

    toolbar_->onDriftChanged = [this] (float v)
    {
        if (! toolbarGestureActive_)
            beginUndoableChange();
        applyToTargetNotes ([v] (ApexTuneNote& n) { n.driftAmount = v; });
        notifyModified();
    };

    toolbar_->onModulationChanged = [this] (float v)
    {
        if (! toolbarGestureActive_)
            beginUndoableChange();
        applyToTargetNotes ([v] (ApexTuneNote& n) { n.modulationAmount = v; });
        notifyModified();
    };

    toolbar_->onFormantChanged = [this] (float v)
    {
        if (! toolbarGestureActive_)
            beginUndoableChange();
        applyToTargetNotes ([v] (ApexTuneNote& n) { n.formantShift = v; });
        notifyModified();
    };

    toolbar_->onGainChanged = [this] (float v)
    {
        if (! toolbarGestureActive_)
            beginUndoableChange();
        applyToTargetNotes ([v] (ApexTuneNote& n) { n.gainDb = v; });
        notifyModified();
    };

    toolbar_->onSnapToScaleClicked = [this]
    {
        if (state_ == nullptr) return;
        beginUndoableChange();
        if (pitchTrace_ != nullptr && pitchTrace_->hasSelectedNotes())
        {
            for (int idx : pitchTrace_->getSelectedNoteIndices())
                if (idx >= 0 && idx < (int) state_->notes.size())
                    ApexScaleSnapCore::snapNote (state_->notes[(size_t) idx], state_->scaleRoot, state_->scaleType);
        }
        else
        {
            ApexScaleSnapCore::snapAll (*state_);
        }
        notifyModified();
    };

    toolbar_->onRenderClicked = [this]
    {
        if (onRenderRequested) onRenderRequested();
    };

    toolbar_->onBypassToggled = [this] (bool b)
    {
        if (onBypassChanged) onBypassChanged (b);
    };
}

// -----------------------------------------------------------------------------
void ApexTuneEditorComponent::applyToAllNotes (std::function<void (ApexTuneNote&)> fn)
{
    if (state_ == nullptr || ! fn) return;
    for (auto& n : state_->notes) fn (n);
}

void ApexTuneEditorComponent::applyToTargetNotes (std::function<void (ApexTuneNote&)> fn)
{
    if (state_ == nullptr || ! fn) return;
    if (pitchTrace_ != nullptr && pitchTrace_->hasSelectedNotes())
    {
        for (int idx : pitchTrace_->getSelectedNoteIndices())
            if (idx >= 0 && idx < (int) state_->notes.size())
                fn (state_->notes[(size_t) idx]);
        return;
    }
    applyToAllNotes (std::move (fn));
}

ApexTuneEditorComponent::HistoryItem ApexTuneEditorComponent::checkpoint(bool scaleOnly) const
{
    if (!scaleOnly)
    {
        HistoryItem item{*state_,false};
        item.state.alternate.reset();
        return item;
    }
    // A scale change only needs the previous reference, even for a long take.
    HistoryItem item;
    item.scaleOnly = true;
    item.state.scaleRoot = state_->scaleRoot;
    item.state.scaleType = state_->scaleType;
    item.state.followProjectScale = state_->followProjectScale;
    return item;
}

void ApexTuneEditorComponent::beginUndoableChange(bool scaleOnly)
{
    if (state_ == nullptr || applyingHistory_) return;
    if (!scaleOnly && !undoStack_.empty() && !undoStack_.back().scaleOnly
        && undoStack_.back().state.renderVersion == state_->renderVersion) return;
    undoStack_.push_back(checkpoint(scaleOnly));
    if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
}

bool ApexTuneEditorComponent::restoreHistory(History& source, History& destination)
{
    if (!state_ || source.empty()) return false;
    applyingHistory_ = true;
    auto item = std::move(source.back());
    source.pop_back();
    destination.push_back(checkpoint(item.scaleOnly));
    if (item.scaleOnly)
    {
        state_->scaleRoot = item.state.scaleRoot;
        state_->scaleType = item.state.scaleType;
        state_->followProjectScale = item.state.followProjectScale;
        syncLinkedScale();
        pitchTrace_->setScaleInfo(state_->scaleRoot,state_->scaleType);
        syncToolbarFromState();
        repaint();
    }
    else
    {
        item.state.renderVersion = state_->renderVersion + 1;
        item.state.alternate=state_->alternate;
        item.state.bypassed=state_->bypassed;
        item.state.clipLocal=state_->clipLocal;
        *state_ = std::move(item.state);
        syncChildStateViews();
    }
    applyingHistory_ = false;
    if (item.scaleOnly && onScaleMetadataChanged) onScaleMetadataChanged(true);
    else if (onStateModified) onStateModified();
    return true;
}

bool ApexTuneEditorComponent::undo() { return restoreHistory(undoStack_,redoStack_); }
bool ApexTuneEditorComponent::redo() { return restoreHistory(redoStack_,undoStack_); }

void ApexTuneEditorComponent::syncToolbarFromState()
{
    all_.setEnabled(state_ != nullptr && std::any_of(state_->notes.begin(), state_->notes.end(),
                                                        [](const auto& n){ return n.voiced; }));
    all_.setToggleState(pitchTrace_->allVoicedNotesSelected(), juce::dontSendNotification);
    if (state_ == nullptr || toolbar_ == nullptr) return;

    const auto selected = pitchTrace_->getSelectedNoteIndex();
    pianoGrid_->setHighlightedMidi(selected >= 0 && selected < (int)state_->notes.size()
        ? juce::roundToInt(state_->notes[(size_t)selected].targetMidi) : -1);
    toolbar_->setScale (state_->scaleRoot, state_->scaleType);
    toolbar_->setFollowProject(state_->followProjectScale);
    repaint(0,0,juce::jmax(0,start_.getX()),46);

    std::vector<const ApexTuneNote*> notesToInspect;
    if (pitchTrace_ != nullptr && pitchTrace_->hasSelectedNotes())
    {
        for (int idx : pitchTrace_->getSelectedNoteIndices())
            if (idx >= 0 && idx < (int) state_->notes.size())
                notesToInspect.push_back (&state_->notes[(size_t) idx]);
    }

    if (notesToInspect.empty())
    {
        for (const auto& n : state_->notes)
            notesToInspect.push_back (&n);
    }

    if (notesToInspect.empty())
        return;

    const auto& first = *notesToInspect.front();
    bool sameCorr = true, sameDrift = true, sameMod = true, sameForm = true;

    for (const auto* note : notesToInspect)
    {
        const auto& n = *note;
        if (n.correctionAmount != first.correctionAmount) sameCorr = false;
        if (n.driftAmount != first.driftAmount) sameDrift = false;
        if (n.modulationAmount != first.modulationAmount) sameMod = false;
        if (n.formantShift != first.formantShift) sameForm = false;
    }

    if (sameCorr)  toolbar_->setCorrectionValue (first.correctionAmount);
    if (sameDrift) toolbar_->setDriftValue      (first.driftAmount);
    if (sameMod)   toolbar_->setModulationValue (first.modulationAmount);
    if (sameForm)  toolbar_->setFormantValue    (first.formantShift);

    bool sameGain = true;
    for (const auto* note : notesToInspect)
        if (note->gainDb != first.gainDb) sameGain = false;
    if (sameGain)  toolbar_->setGainValue (first.gainDb);
    toolbar_->setMixedValues({!sameCorr, !sameDrift, !sameMod, !sameForm, !sameGain});
}

void ApexTuneEditorComponent::syncChildStateViews()
{
    syncLinkedScale();
    if (pitchTrace_ != nullptr)
    {
        pitchTrace_->setClipState (state_);
        if (state_ != nullptr)
            pitchTrace_->setScaleInfo (state_->scaleRoot, state_->scaleType);
        pitchTrace_->repaint();
    }
    syncToolbarFromState();
    repaint();
}

void ApexTuneEditorComponent::markGestureUndoStarted()
{
    toolbarGestureActive_ = true;
    beginUndoableChange();
}

void ApexTuneEditorComponent::markGestureUndoEnded()
{
    toolbarGestureActive_ = false;
}

// -----------------------------------------------------------------------------
void ApexTuneEditorComponent::notifyModified(bool original)
{
    if (state_) state_->useOriginalAudio = original;
    if (state_ != nullptr && ! applyingHistory_) state_->renderVersion++;
    syncToolbarFromState();
    if (pitchTrace_ != nullptr) pitchTrace_->repaint();
    if (onStateModified) onStateModified();
}

bool ApexTuneEditorComponent::keyPressed (const juce::KeyPress& key)
{
    const bool command = key.getModifiers().isCommandDown() || key.getModifiers().isCtrlDown();
    if (key == juce::KeyPress::escapeKey)
    {
        if (pitchTrace_ != nullptr) pitchTrace_->clearSelectedNotes();
        return true;
    }

    if (key.getKeyCode() == juce::KeyPress::upKey)
        return pitchTrace_ != nullptr && pitchTrace_->nudgeSelectedNotes (1.0f, key.getModifiers().isShiftDown());
    if (key.getKeyCode() == juce::KeyPress::downKey)
        return pitchTrace_ != nullptr && pitchTrace_->nudgeSelectedNotes (-1.0f, key.getModifiers().isShiftDown());

    if (!command && !key.getModifiers().isAltDown())
    {
        using Tool = ApexTunePitchTraceComponent::Tool;
        switch (juce::CharacterFunctions::toLowerCase(key.getTextCharacter()))
        {
            case 'h': if (pitchTrace_->boxSelection()) toggleBox(); return true;
            case 'p': setTool(Tool::pitch); return true;
            case 's': toggleBox(); return true;
            case 'c': setTool(Tool::cut); return true;
            case 'v': setTool(Tool::modulation); return true;
            case 'd': setTool(Tool::drift); return true;
            case 'b': setTool(Tool::contour); return true;
            default: break;
        }
    }
    if (! command) return false;

    const auto c = juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) key.getTextCharacter());
    if (c == 'z') return key.getModifiers().isShiftDown() ? redo() : undo();
    if (c == 'y') return redo();
    if (c == 'a')
    {
        if (pitchTrace_ != nullptr) pitchTrace_->selectAllNotes();
        return true;
    }
    if (c == 't')
        return pitchTrace_ != nullptr && pitchTrace_->splitSelectedNotes();
    if (c == 'j')
        return pitchTrace_ != nullptr && pitchTrace_->mergeSelectedNotes();
    return false;
}

void ApexTuneEditorComponent::timerCallback()
{
    if (pitchTrace_ == nullptr) return;
    const int64_t pos = transportPositionProvider_ ? transportPositionProvider_() : -1;
    pitchTrace_->setPlayheadSample (pos);
    if (readLoop)
    {
        const auto range = readLoop();
        pitchTrace_->setTransportLoop(range);
        loop_.setToggleState(range.first < range.second,juce::dontSendNotification);
    }
}

// -----------------------------------------------------------------------------
void ApexTuneEditorComponent::paint (juce::Graphics& g)
{
    g.fillAll(Col::VocalTune::background());
    auto header = getLocalBounds().removeFromTop(46);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff291a36), header.getTopLeft().toFloat(),
                                           Col::VocalTune::toolbarBg(), header.getTopRight().toFloat(), false));
    g.fillRect(header);
    auto brand = header.reduced(9, 2).withRight(start_.getX()-3);
    if (brand.getWidth() >= 180)
        APEX::SpaceUI::text(g,"APEX",brand.removeFromLeft(53),17,APEX::SpaceUI::accent());
    if (brand.getWidth() >= 215)
        APEX::SpaceUI::text(g,"Vocal Tune",brand.removeFromLeft(85),14);
    if (state_ && brand.getWidth() >= 80)
    {
        auto top = brand.removeFromTop(23);
        const bool chromatic = state_->scaleType.equalsIgnoreCase("Chromatic");
        auto key = chromatic ? juce::String("Chromatic")
            : state_->scaleRoot.upToFirstOccurrenceOf(" ",false,false)+" "+state_->scaleType;
        const int selected = pitchTrace_->getSelectedNoteIndex();
        if (juce::isPositiveAndBelow(selected,(int)state_->notes.size()) && top.getWidth()>112)
        {
            const auto reading=pitchTrace_->readingFor(state_->notes[(size_t)selected]);
            const bool detail=top.getWidth()>=130;
            auto badge=top.removeFromRight(detail?68:35).reduced(1,2);
            g.setColour(Col::VocalTune::noteFill(reading.inScale,reading.offset()));
            g.fillRoundedRectangle(badge.toFloat(),5.f);
            auto label=juce::MidiMessage::getMidiNoteName(juce::jlimit(0,127,reading.midi),true,true,4);
            if (detail) label << (reading.cents>0?" +":" ") << reading.cents << " ct";
            APEX::SpaceUI::text(g,label,
                                badge,11.f,juce::Colours::white,juce::Justification::centred);
        }
        g.setColour(juce::Colour(0xfff5edf9));
        g.setFont(juce::FontOptions(13.5f,juce::Font::bold));
        g.drawText(key,top,juce::Justification::centredLeft,true);
        auto legend = [&](bool inScale, bool offset, const juce::String& label,int width)
        {
            auto cell=brand.removeFromLeft(width);
            g.setColour(Col::VocalTune::noteFill(inScale,offset));
            g.fillRoundedRectangle(cell.removeFromLeft(9).withSizeKeepingCentre(9,8).toFloat(),2.f);
            g.setColour(juce::Colour(0xffdad3e9));
            g.setFont(juce::FontOptions(11.f));
            g.drawText(label,cell.withTrimmedLeft(3),juce::Justification::centredLeft);
        };
        const int w=brand.getWidth();
        const bool wide=chromatic || w>=143;
        legend(true,false,wide?"In tune":"In",wide?55:28);
        legend(true,true,w<105?"ct":"Offset",chromatic?w-55:w<105?26:49);
        if (!chromatic) legend(false,false,"Out",brand.getWidth());
    }

    if (state_ == nullptr)
    {
        g.setColour (Col::VocalTune::textDim());
        g.setFont (juce::Font (14.0f, juce::Font::plain));
        g.drawText ("No clip loaded",
                    getLocalBounds(),
                    juce::Justification::centred);
    }
}

// -----------------------------------------------------------------------------
void ApexTuneEditorComponent::resized()
{
    if (getWidth() <= 0 || getHeight() <= 0) return;

    auto area = getLocalBounds();

    auto actions = area.removeFromTop(46).reduced(4, 1);
    const bool compact = getWidth() < 880 || getHeight() < 460;
    const int unit = juce::jlimit(38, 56, (getWidth() - 175) / 10);
    auto place = [&](juce::Button& button, int width) { button.setBounds(actions.removeFromRight(width).reduced(1, 2)); };
    place(done_, unit); place(controls_, unit + 14); place(undo_, unit);
    place(all_, unit); place(select_, unit); place(tools_, unit + 20);
    actions.removeFromRight(5);
    place(loop_, unit); place(stop_, unit); place(play_, unit); place(start_, unit);
    controls_.setToggleState(controlsExpanded_, juce::dontSendNotification);
    toolbar_->setVisible(controlsExpanded_);
    if (controlsExpanded_)
        toolbar_->setBounds(area.removeFromTop(juce::jlimit(92,kToolbarHeight,getHeight()/3)));
    for (auto* b : {&zoomOut_, &zoomIn_, &pitchOut_, &pitchIn_}) b->setVisible(controlsExpanded_);
    if (controlsExpanded_)
    {
        actions = toolbar_->zoomArea().translated(toolbar_->getX(),toolbar_->getY());
        const int zoomWidth = actions.getWidth()/4;
        place(pitchIn_, zoomWidth); place(pitchOut_, zoomWidth); place(zoomIn_, zoomWidth); place(zoomOut_, zoomWidth);
    }

    if (pianoGrid_ != nullptr)
        pianoGrid_->setBounds (area.removeFromLeft (compact ? 50 : kPianoWidth).withTrimmedTop(ApexTunePitchTraceComponent::rulerHeight));

    if (pitchTrace_ != nullptr)
        pitchTrace_->setBounds (area);
}

}} // namespace apex::vocaltune
