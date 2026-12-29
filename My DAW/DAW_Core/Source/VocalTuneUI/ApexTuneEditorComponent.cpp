// =============================================================================
//  ApexTuneEditorComponent.cpp
//  Lays out the three child components, wires toolbar callbacks to clipState
//  mutations, and forwards modifications upward.
//
//  Drop-in: Source/VocalTuneUI/ApexTuneEditorComponent.cpp
// =============================================================================

#include "../UICore/GraphicsQuality.h"
#include "ApexTuneEditorComponent.h"
#include "../PluginHostCore/ApexLitePluginPaint.h"
#include "../AutomationCore/AutomationPencilGesture.h"
#include "ApexTuneColors.h"
// Windows RPC headers can define "small" as char before the arranger theme is included.
#ifdef small
 #undef small
#endif
#include "../UICore/ApexRadialContextMenu.h"
#include "../UICore/ApexRadialSelection.h"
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
        if (tool == Tool::pan)
        {
            p.startNewSubPath(10,2); p.lineTo(10,18);
            p.startNewSubPath(2,10); p.lineTo(18,10);
            p.startNewSubPath(7,5); p.lineTo(10,2); p.lineTo(13,5);
            p.startNewSubPath(7,15); p.lineTo(10,18); p.lineTo(13,15);
            p.startNewSubPath(5,7); p.lineTo(2,10); p.lineTo(5,13);
            p.startNewSubPath(15,7); p.lineTo(18,10); p.lineTo(15,13);
        }
        else if (tool == Tool::pitch)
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
    constexpr int kToolbarHeight = 94;
    constexpr int kPianoWidth    = 64;
}

// -----------------------------------------------------------------------------
ApexTuneEditorComponent::ApexTuneEditorComponent()
{
    setWantsKeyboardFocus (true);
    getProperties().set("apexPencilAutomation", true);
    toolbar_    = std::make_unique<ApexTuneToolBarComponent>();
    pianoGrid_  = std::make_unique<ApexTunePianoGridComponent>();
    pitchTrace_ = std::make_unique<ApexTunePitchTraceComponent>();

    addAndMakeVisible (*toolbar_);
    addAndMakeVisible (*pianoGrid_);
    addAndMakeVisible (*pitchTrace_);

    setLookAndFeel(&skin_);
    for (juce::Button* button : std::array<juce::Button*, 15>{&fit_, &tools_, &all_, &loop_, &select_, &undo_, &zoomOut_, &zoomIn_,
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
    all_.setTooltip("Select every voiced note in this clip. Tap again to clear the selection.");
    undo_.setTooltip("Undo the last edit. Open Tools and choose Edit for Redo.");
    start_.setTooltip("Return the playhead to the project start.");
    play_.setTooltip("Play the project from the current position.");
    stop_.setTooltip("Stop project playback.");
    done_.setTooltip("Close Vocal Tune and return to the arrangement.");
    zoomIn_.setTooltip("Zoom in horizontally for precise timing. Pinch sideways over the notes for finer control.");
    zoomOut_.setTooltip("Zoom out horizontally to see more of the phrase.");
    pitchIn_.setTooltip("Enlarge pitch rows vertically. Drag the piano keys up or down to move through pitches.");
    pitchOut_.setTooltip("Reduce pitch row height to see more notes at once.");
    fit_.setTitle("Fit clip or focus selection");
    fit_.setTooltip("Fit the take to the grid. Select notes to focus on them instead. F fits the clip, Z focuses.");
    fit_.onClick = [this] { pitchTrace_->fitZoom(pitchTrace_->hasSelectedNotes()); };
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
    pitchTrace_->onMidiRangeChanged = [this](int lo, int hi, float offset) { pianoGrid_->setMidiRange(lo, hi, offset); };
    pianoGrid_->onPan = [this](float bottom, int rows) { pitchTrace_->setPitchWindow(bottom, rows); };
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
    if (over || down || hasKeyboardFocus(false)) {
        g.setColour(juce::Colour(0x24ff85bf));
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(2,3),8.f);
    }
    g.setColour(down ? APEX::SpaceUI::accent() : getButtonText()=="Play" ? juce::Colour(0xffff7cb4) : juce::Colour(0xffe5e1f3));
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
    const bool lit=getToggleState(), done=getButtonText()=="Done";
    const bool fit=getButtonText()=="Fit" || getButtonText()=="Focus";
    const auto accent=juce::Colour(done || fit ? 0xff72ead8 : 0xffff87bd);
    const auto face=getLocalBounds().toFloat().reduced(1.f,2.f);
    const bool zoom=getButtonText().length()==2;
    const bool hot=over || down || hasKeyboardFocus(false);
    g.setColour(lit || done ? accent.withAlpha(hot?.28f:.15f) :
                juce::Colour(hot?0xff333148:zoom?0xff191a2b:0xff212032));
    g.fillRoundedRectangle(face,8.f);
    g.setColour(lit || done ? accent.withAlpha(.70f) : juce::Colour(hot?0xffa296c0:0xff39384e));
    g.drawRoundedRectangle(face,8.f,hasKeyboardFocus(false)?1.6f:1.f);
    g.setColour(lit || done ? accent : juce::Colour(isEnabled()?0xffedeaf8:0xff9893ac));
    if (fit) g.setColour(accent);
    if (zoom)
    {
        // Both axes are recognisable even when the text labels cannot fit.
        const bool horizontal=getButtonText().startsWith("T");
        const auto colour=juce::Colour(horizontal?0xff76e6de:0xffff96c4);
        const float cx=face.getCentreX()-6.5f, cy=face.getCentreY();
        g.setColour(colour);
        juce::Path mark;
        mark.startNewSubPath(-6,0); mark.lineTo(6,0);
        for (const float side : {-1.f,1.f})
        {
            mark.startNewSubPath(3*side,-3); mark.lineTo(6*side,0); mark.lineTo(3*side,3);
        }
        const auto transform=juce::AffineTransform::rotation(horizontal?0.f:juce::MathConstants<float>::halfPi)
                                 .translated(cx,cy);
        g.strokePath(mark,juce::PathStrokeType(1.6f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded),transform);
        g.setColour(juce::Colour(0xfff3eefc));
        g.drawLine(cx+10,cy,cx+18,cy,1.8f);
        if (getButtonText().endsWith("+")) g.drawLine(cx+14,cy-4,cx+14,cy+4,1.8f);
        return;
    }
    if (lit) g.fillRoundedRectangle(face.getCentreX()-6,face.getBottom()-4,12.f,1.8f,.9f);
    g.setFont(juce::FontOptions(getWidth()<49?11.25f:12.5f,juce::Font::bold));
    auto label=getButtonText();
    g.drawFittedText(label,getLocalBounds().reduced(2,0),juce::Justification::centred,1);
}

void ApexTuneEditorComponent::toggleBox()
{
    const bool enabled = !pitchTrace_->boxSelection();
    pitchTrace_->setBoxSelection(enabled);
    select_.setToggleState(enabled,juce::dontSendNotification);
}

void ApexTuneEditorComponent::handleCommandMessage(int command)
{
    using Pen = DAW::AutomationPencilGesture;
    if (!pitchTrace_->canSwitchPencilTool()) return;
    if (command == Pen::togglePrevious || (command == Pen::toggleEraser && pitchTrace_->erasingPoints()))
        setTool(previousTool_);
    else if (command == Pen::toggleEraser)
    {
        previousTool_ = tools_.active;
        setTool(Tool::contour);
        pitchTrace_->setPointEraser(true);
        tools_.setButtonText("Erase");
        tools_.setTitle("Erase curve points");
        tools_.setTooltip("Tap a solid curve point with the pen to remove it. Switch back to resume editing.");
    }
}

void ApexTuneEditorComponent::setTool(Tool mode)
{
    const char* label = mode == Tool::pan ? "Tools" : nullptr;
    for (const auto& info : vocalTools)
        if (info.tool == mode) label = info.label;
    if (label == nullptr) return;

    pitchTrace_->setPointEraser(false);
    if (tools_.active != mode) previousTool_ = tools_.active;
    lastEditingTool = tools_.active = mode;
    tools_.setButtonText(label);
    tools_.setTitle(mode == Tool::pan ? juce::String("Tools") : juce::String("Tools: ") + label);
    const char* guide = mode == Tool::pan ? "Drag to pan without editing notes. Tap here to choose a tool."
        : mode == Tool::contour ? "Drag a hollow point or the line to shape pitch. Hold a solid point, then release to reset or delete it."
        : mode == Tool::pitch ? "Drag a note vertically to tune it. Hold and release for note actions. Tap here to change tools."
        : mode == Tool::cut ? "Tap a note where you want to split it. Choose Edit in Tools to glue selected notes."
        : mode == Tool::drift ? "Drag a note to adjust slow pitch movement. Tap here to change tools."
        : "Drag a note to adjust vibrato depth. Tap here to change tools.";
    tools_.setTooltip(guide);
    pitchTrace_->setTool(mode);
    if (pitchTrace_->boxSelection()) toggleBox();
    tools_.repaint();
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
    edit.addItem(14,"Fit clip",state_ != nullptr);
    edit.addItem(15,"Focus notes",pitchTrace_->hasSelectedNotes());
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
        if (action == info.id)
        {
            setTool(DAW::ApexRadialSelection::toggle(tools_.active, info.tool, Tool::pan));
            return;
        }
    switch (action)
    {
        case 14: pitchTrace_->fitZoom(false); break;
        case 15: pitchTrace_->fitZoom(true); break;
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
        beforeParameterChange();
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
        beforeParameterChange();
        applyToTargetNotes ([v] (ApexTuneNote& n) { n.driftAmount = v; });
        notifyModified();
    };

    toolbar_->onModulationChanged = [this] (float v)
    {
        beforeParameterChange();
        applyToTargetNotes ([v] (ApexTuneNote& n) { n.modulationAmount = v; });
        notifyModified();
    };

    toolbar_->onFormantChanged = [this] (float v)
    {
        beforeParameterChange();
        applyToTargetNotes ([v] (ApexTuneNote& n) { n.formantShift = v; });
        notifyModified();
    };

    toolbar_->onGainChanged = [this] (float v)
    {
        beforeParameterChange();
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

    fit_.setButtonText(pitchTrace_->hasSelectedNotes() ? "Focus" : "Fit");
    const auto selected = pitchTrace_->getSelectedNoteIndex();
    pianoGrid_->setTonic(state_->scaleType.equalsIgnoreCase("Chromatic") ? -1 :
                         ApexScaleSnapCore::pitchClassFromRoot(state_->scaleRoot));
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

    selectionCount_ = (int) notesToInspect.size();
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
    toolbarGestureChanged_ = false;
}

// Beginning a slider hold for help must not clear the redo stack.
void ApexTuneEditorComponent::beforeParameterChange()
{
    if (toolbarGestureActive_ && toolbarGestureChanged_) return;
    beginUndoableChange();
    toolbarGestureChanged_ = true;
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
        if (pitchTrace_ && pitchTrace_->hasSelectedNotes()) pitchTrace_->clearSelectedNotes();
        else if (onCloseEditor) closeEditor();
        else return false;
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
            case 'f': pitchTrace_->fitZoom(false); return true;
            case 'z': pitchTrace_->fitZoom(true); return true;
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
    if (pitchTrace_ == nullptr || (getParentComponent() && !isShowing())) return;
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
    if (::DAW::graphics::isLite())
    {
        g.setColour(::APEX::LitePluginPaint::panel);
    }
    else
    {
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff24182e), header.getTopLeft().toFloat(),
                                               Col::VocalTune::toolbarBg(), header.getTopRight().toFloat(), false));
    }
    g.fillRect(header);
    auto brand = header.reduced(7, 2).withTrimmedLeft(overviewInset_).withRight(
        (hostTransportOnly_ ? tools_.getX() : start_.getX()) - 3);
    if (pianoGrid_->getY()>0)
    {
        auto gutter=juce::Rectangle<int>(0,pianoGrid_->getY()-ApexTunePitchTraceComponent::rulerHeight,
                                         pianoGrid_->getWidth(),ApexTunePitchTraceComponent::rulerHeight);
        g.setColour(juce::Colour(0xff1b192b));
        g.fillRect(gutter);

    }
    if (brand.getWidth() >= 183)
        APEX::SpaceUI::text(g,"APEX",brand.removeFromLeft(53),17,APEX::SpaceUI::accent());
    if (brand.getWidth() >= 215)
        APEX::SpaceUI::text(g,"Vocal Tune",brand.removeFromLeft(85),14);
    if (state_ && brand.getWidth() >= 48)
    {
        auto top = brand.removeFromTop(23);
        const bool chromatic = state_->scaleType.equalsIgnoreCase("Chromatic");
        auto key = chromatic ? juce::String("Chromatic")
            : state_->scaleRoot.upToFirstOccurrenceOf(" ",false,false)+" "+state_->scaleType;
        const int selected = pitchTrace_->getSelectedNoteIndex();
        if (top.getWidth()>112 && (selectionCount_>1 || (selectionCount_==0 && controlsExpanded_)))
        {
            auto badge=top.removeFromRight(66).reduced(1,2);
            const auto accent=juce::Colour(0xff7de5d5);
            g.setColour(accent.withAlpha(.14f));
            g.fillRoundedRectangle(badge.toFloat(),5.f);
            const auto scope=selectionCount_>1 ? juce::String(selectionCount_)+" notes" : juce::String("All notes");
            APEX::SpaceUI::text(g,scope,badge,11.f,accent,juce::Justification::centred);
        }
        else if (juce::isPositiveAndBelow(selected,(int)state_->notes.size()) && top.getWidth()>112)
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
        if (w<100)
        {
            auto dot=[&](bool in,bool offset,const juce::String& mark)
            {
                auto r=brand.removeFromLeft(w/(chromatic?2:3)).reduced(1,2);
                g.setColour(Col::VocalTune::noteFill(in,offset));
                g.fillRoundedRectangle(r.toFloat(),4.f);
                g.setColour(juce::Colours::white);
                g.setFont(juce::FontOptions(10.5f,juce::Font::bold));
                g.drawFittedText(mark,r,juce::Justification::centred,1);
            };
            dot(true,false,"In"); dot(true,true,"ct");
            if (!chromatic) dot(false,false,"Out");
            return;
        }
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
    const bool compact = getWidth() < 880;
    const bool wrap=getWidth()<540 && !hostTransportOnly_;
    const int unit = wrap ? juce::jlimit(36,64,(getWidth()-42)/6)
                          : juce::jlimit(38,56,(getWidth()-176-overviewInset_)/10);
    const auto transport=actions;
    if (wrap) actions=area.removeFromTop(42).reduced(4,0);
    auto place = [&](juce::Button& button, int width) { button.setBounds(actions.removeFromRight(width).reduced(1, 0)); };
    if (!hostTransportOnly_) place(done_, unit);
    place(controls_, unit + 14); place(undo_, unit);
    place(all_, unit); place(select_, unit); place(tools_, unit + 20);
    if (wrap) actions=transport;
    else actions.removeFromRight(5);
    const int transportWidth=wrap?juce::jmin(48,unit):unit;
    if (!hostTransportOnly_)
    {
        place(loop_, transportWidth); place(stop_, transportWidth);
        place(play_, transportWidth); place(start_, transportWidth);
    }
    controls_.setToggleState(controlsExpanded_, juce::dontSendNotification);
    toolbar_->setVisible(controlsExpanded_);
    if (controlsExpanded_)
        toolbar_->setBounds(area.removeFromTop(getWidth() < 540 ? 136 : compact ? 88 : kToolbarHeight));
    for (auto* b : {&zoomOut_, &zoomIn_, &pitchOut_, &pitchIn_}) b->setVisible(controlsExpanded_);
    if (controlsExpanded_)
    {
        actions = toolbar_->zoomArea().translated(toolbar_->getX(),toolbar_->getY());
        const int zoomWidth = actions.getWidth()/4;
        place(pitchIn_, zoomWidth); place(pitchOut_, zoomWidth); place(zoomIn_, zoomWidth); place(zoomOut_, zoomWidth);
    }

    if (pianoGrid_ != nullptr)
        pianoGrid_->setBounds (area.removeFromLeft (compact ? 50 : kPianoWidth).withTrimmedTop(ApexTunePitchTraceComponent::rulerHeight));

    fit_.setBounds(0, area.getY(), pianoGrid_->getWidth(), ApexTunePitchTraceComponent::rulerHeight);
    if (pitchTrace_ != nullptr)
        pitchTrace_->setBounds (area);
}

}} // namespace apex::vocaltune
