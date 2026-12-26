// Included in the ArrangementEditor namespace in ArrangementViewCore.cpp.
// Owned by the core, presented on the workspace so no track geometry changes.
struct ArrangementViewCore::LaneStack final : juce::Component, private juce::Timer
{
    using Frame = AutomationPanel::Frame;
    using Mode = apex::automation::AutomationMode;
    using Sheet = DAW::UI::ApexSelectionSheet;
    static constexpr int header = AutomationPanel::header, ruler = AutomationPanel::ruler;
    static constexpr int maskHeight = 88;

    struct Row final : juce::Component
    {
        juce::String key, title;
        juce::Colour colour;
        juce::TextButton power;
        juce::Component plot;
        std::unique_ptr<DAW::AutomationLaneContainerComponent> samples;
        std::unique_ptr<RecordedAutomationLane> beats;
        LaneStack& panel;
        std::weak_ptr<const apex::automation::AutomationLane::PointVector> lastRecording;
        bool enabled = true;

        explicit Row(LaneStack& p) : panel(p)
        {
            addAndMakeVisible(plot);
            addAndMakeVisible(power);
            power.setTooltip("Enable or bypass this automation");
            power.onClick=[this] { panel.togglePower(*this); };
            addMouseListener(&panel,true);
        }

        void paint(juce::Graphics& g) override
        {
            const bool selected=panel.active==key;
            auto bounds=getLocalBounds();
            auto label=bounds.removeFromLeft(panel.column);
            g.fillAll(juce::Colour(0xff0b111d));
            g.setColour(colour.withAlpha(selected ? .14f : .035f));
            g.fillRect(label);
            if (selected)
            {
                g.setColour(colour);
                g.fillRect(0,0,3,getHeight());
            }
            g.setColour(colour);
            g.setFont(14.f);
            g.drawFittedText(title,label.reduced(6,2).withTrimmedBottom(34),juce::Justification::centred,2);
            g.setColour(juce::Colour(0xff30384b));
            g.drawHorizontalLine(0,0.f,float(getWidth()));
            g.reduceClipRegion(bounds);
            panel.grid(g,bounds,false);
            if (panel.wave.isValid() && panel.waves)
            {
                g.setColour(panel.waveColour.withAlpha(AutomationPanel::ghostOpacity(selected)));
                g.drawImage(panel.wave,bounds.toFloat(),juce::RectanglePlacement::stretchToFit,true);
            }
        }
    };

    struct Slice
    {
        std::shared_ptr<const WaveformPeakData> peaks;
        AutomationPanel::Window window;
        int x, width;
        bool operator==(const Slice& other) const
        { return peaks==other.peaks && window==other.window && x==other.x && width==other.width; }
    };

    ArrangementViewCore& owner;
    DAW::TrackID track;
    juce::String active;
    juce::StringArray drafts;
    std::vector<Slice> used, next;
    juce::Image wave;
    juce::Colour waveColour;
    juce::Component body;
    juce::Viewport viewport;
    juce::TextButton selector, add, ghost{"Wave"}, mini{"-"}, full, close{"X"}, less{"-"}, more{"+"};
    std::vector<std::unique_ptr<Row>> rows;
    Frame request, frame, initial;
    int lastScroll=0, column=0, offset=0, graphWidth=0, rowHeight=0, panStart=0, lastMaskWidth=0;
    double pixels=0, bpm=0;
    bool maximised=false, minimised=false, waves=true;
    enum class Action { idle, move, resize, pan, scroll };
    Action drag=Action::idle;
    juce::Point<int> down;
    juce::String pressed;
    int rulerEnd=0;

    explicit LaneStack(ArrangementViewCore& core) : owner(core)
    {
        setViewportIgnoreDragFlag(true);
        addAndMakeVisible(viewport);
        viewport.setViewedComponent(&body,false);
        viewport.setScrollBarsShown(true,false);
        viewport.setScrollBarThickness(12);
        viewport.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::never);
        for (auto* b : {&selector,&add,&ghost,&mini,&full,&close,&less,&more})
        {
            addAndMakeVisible(b);
            b->setColour(juce::TextButton::buttonColourId,juce::Colour(0xff292236));
            b->setColour(juce::TextButton::buttonOnColourId,juce::Colour(0xff165364));
        }
        ghost.setToggleState(true,juce::dontSendNotification);
        ghost.setTooltip("Show the track waveform behind all curves");
        full.setTooltip("Expand or restore");
        mini.setTooltip("Minimise or restore");
        selector.setTooltip("Choose track");
        add.setTooltip("Add or select an automation parameter");
        less.setTooltip("Zoom out");
        more.setTooltip("Zoom in");
        selector.onClick=[this] { chooseTrack(); };
        add.onClick=[this] { if (owner.onLaneTarget) owner.onLaneTarget(track); };
        ghost.onClick=[this]
        {
            waves=!waves;
            ghost.setToggleState(waves,juce::dontSendNotification);
            updateWave();
        };
        mini.onClick=[this] { minimised=!minimised; position(); };
        full.onClick=[this] { maximised=!maximised; minimised=false; position(); };
        close.onClick=[this]
        {
            const juce::Component::SafePointer<LaneStack> weak(this);
            juce::MessageManager::callAsync([weak]
            { if (weak) weak->owner.setLaneStack({}); });
        };
        less.onClick=[this] { owner.zoomStep(false,false); };
        more.onClick=[this] { owner.zoomStep(false,true); };
        startTimerHz(5);
    }

    DAW::Track* current() const
    { return owner.m_engineTrackManager ? owner.m_engineTrackManager->getTrack(track) : nullptr; }

    void chooseTrack()
    {
        auto ids=owner.getVisibleTrackIds();
        std::vector<Sheet::Choice> choices;
        for (size_t i=0;i<ids.size();++i)
            if (auto* t=owner.m_engineTrackManager->getTrack(ids[i]))
                if (!t->isMaster() || owner.laneControls.count(ids[i]))
                    choices.push_back({int(i)+1,t->getName(),{},false,true,track==ids[i]});
        Sheet::show(selector,"Automation track",std::move(choices),
            [weak=SafePointer<LaneStack>(this),ids](int n)
            {
                if (!weak || n<1 || n>int(ids.size())) return;
                auto& core=weak->owner;
                const auto id=ids[size_t(n-1)];
                auto* t=core.m_engineTrackManager ? core.m_engineTrackManager->getTrack(id) : nullptr;
                if (!t || weak->track==id || core.m_viewOnlyMode) return;
                if (!t->isAutomationVisible()) t->setAutomationVisible(true);
                if (!core.laneControls.count(id)) core.showAutomationLane(id,t->getActiveAutomationParameterId());
                core.setLaneStack(id);
            });
    }

    void togglePower(Row& row)
    {
        auto* t=current();
        if (!t || t->isAutomationMuted() || owner.m_viewOnlyMode) return;
        auto& modes=apex::automation::AutomationModeState::getInstance();
        auto id=apexIdForVisibleTarget(track,row.key);
        if (row.key.startsWith("plugin.") && !isApexAutomationKeyForTrack(track,row.key))
            id=apex::automation::AutomationParameterKeyRegistry::getInstance().findID("plugin."+track+".core."+row.key);
        if (row.samples) owner.m_automationManager->setLaneEnabled(track,row.key,!row.enabled);
        if (id!=apex::automation::kInvalidParameterID && owner.hasApexAutomationLane(id))
        {
            // Never implicitly arm Write/Touch when bringing a curve back.
            if (row.enabled) modes.setMode(id,Mode::Off);
            else if (modes.getMode(id)==Mode::Off) modes.setMode(id,Mode::Read);
        }
        syncPower();
        owner.repaint();
    }

    void syncPower()
    {
        auto* t=current();
        if (!t) return;
        for (auto& item : rows)
        {
            auto& r=*item;
            const auto* lane=owner.m_automationManager->findLane(track,r.key);
            auto id=apexIdForVisibleTarget(track,r.key);
            if (r.key.startsWith("plugin.") && !isApexAutomationKeyForTrack(track,r.key))
                id=apex::automation::AutomationParameterKeyRegistry::getInstance().findID("plugin."+track+".core."+r.key);
            const bool read=id==apex::automation::kInvalidParameterID
                || !owner.hasApexAutomationLane(id)
                || apex::automation::AutomationModeState::getInstance().getMode(id)!=Mode::Off;
            r.enabled=(!r.samples || !lane || lane->isEnabled()) && read;
            if (r.beats)
            {
                auto ppq=apex::automation::AutomationLaneStore::getInstance().findLane(id);
                auto snapshot=ppq ? ppq->getSnapshot() : nullptr;
                if (snapshot!=r.lastRecording.lock())
                {
                    r.lastRecording=snapshot;
                    r.beats->repaint();
                }
            }
            r.power.setEnabled(!t->isAutomationMuted());
            const bool edit=r.enabled && !t->isAutomationMuted();
            r.power.setButtonText(edit ? "On" : "Off");
            r.power.setToggleState(edit,juce::dontSendNotification);
            r.plot.setInterceptsMouseClicks(edit,edit);
            if (r.beats) r.beats->setEditable(edit);
            r.plot.setAlpha(edit ? 1.f : .45f);
        }
    }

    void timerCallback() override
    {
        auto* t=current();
        setVisible(t && owner.isShowing() && t->isAutomationVisible()
                   && !owner.m_viewOnlyMode && !owner.getTrackLaneBounds(track).isEmpty());
        if (!isVisible()) return;
        position();
        if (minimised) return;
        syncPower();
        updateWave();
    }

    void updateWave()
    {
        auto* t=current();
        if (!waves || !t || t->isMaster() || graphWidth<=0)
        {
            used.clear();
            if (wave.isValid()) { wave={}; body.repaint(); }
            return;
        }
        auto& tracks=*owner.m_engineTrackManager;
        const auto index=tracks.getTrackIndex(track)+(tracks.hasMasterTrack()?1:0);
        next.clear();
        for (const auto& renderer : owner.m_clipRenderers)
        {
            const auto* c=renderer->getClip();
            if (!c || c->trackIndex!=index) continue;
            const int x=owner.timeToScreenX(c->startTime)-offset;
            const int width=juce::jmax(4,owner.timeToScreenX(c->visualLength()));
            if (x>=graphWidth || int64_t(x)+width<=0) continue;
            const auto p=renderer->getWaveformCache().getPeaksSnapshot();
            if (!p || !p->valid) continue;
            const int n=int(std::min(p->minimums().size(),p->maximums().size()));
            const auto step=p->sourceSamplesPerPeak();
            auto window=AutomationPanel::sourceWindow(c->sourceOffset,c->length,
                p->sourceSampleRate>0 ? p->sourceSampleRate : 44100., c->sourceStartSample,
                c->sourceEndSample,p->totalSamples>0 ? double(p->totalSamples) : n*step,step,n,c->reversed);
            if (window.end>window.first) next.push_back({p,window,x,width});
        }
        if (next==used && lastMaskWidth==graphWidth && waveColour==t->getColor())
        { next.clear(); return; }
        used.swap(next);
        next.clear();
        waveColour=t->getColor();
        lastMaskWidth=graphWidth;
        // One alpha mask across all visible rows. No file reads, PCM copy or audio callbacks.
        if (used.empty()) wave={};
        else
        {
            if (wave.getWidth()!=graphWidth)
                wave=juce::Image(juce::Image::SingleChannel,graphWidth,maskHeight,true,juce::SoftwareImageType());
            else wave.clear(wave.getBounds());
            juce::Image::BitmapData data(wave,juce::Image::BitmapData::writeOnly);
            for (const auto& s : used)
            {
                const auto& lo=s.peaks->minimums();
                const auto& hi=s.peaks->maximums();
                AutomationPanel::project(s.window,lo.data(),hi.data(),int(std::min(lo.size(),hi.size())),
                    s.x,s.width,graphWidth,[&](int x,float low,float high)
                    {
                        const int top=int((1.f-high)*(maskHeight/2));
                        const int bottom=int(std::ceil((1.f-low)*(maskHeight/2)));
                        for (int y=top;y<bottom;++y) *data.getPixelPointer(x,y)=255;
                    });
            }
        }
        body.repaint();
    }

    juce::Rectangle<int> space() const
    {
        auto* host=getParentComponent();
        if (!host) return {};
        auto area=host->getLocalArea(&owner,owner.getViewportVisibleBounds());
        if (area.getWidth()<540) area.setLeft(0);
        return area.getIntersection(host->getLocalBounds()).reduced(4);
    }

    void position()
    {
        const auto area=space();
        if (area.isEmpty()) return;
        frame=AutomationPanel::fit(request,area.getWidth(),area.getHeight(),int(rows.size()),maximised,minimised);
        setBounds(area.getX()+frame.x,area.getY()+frame.y,frame.width,frame.height);
        const auto name=current() ? current()->getName()+juce::String::charToString(0x25be) : juce::String();
        if (selector.getButtonText()!=name) selector.setButtonText(name);
        mini.setButtonText(minimised ? "+" : "-");
        full.setButtonText(maximised ? "Fit" : "Max");
    }

    void resized() override
    {
        const bool small=getWidth()<600;
        auto bar=getLocalBounds().removeFromTop(header).reduced(5,4);
        auto place=[&](juce::TextButton& b,int width) { b.setBounds(bar.removeFromRight(width).reduced(1,0)); };
        const int unit=std::min(36,getWidth()/8);
        place(close,unit); place(full,unit+5); place(mini,unit);
        add.setButtonText(small ? "+" : "+ Add Lane");
        place(add,small ? unit : 96);
        place(ghost,unit+15);
        bar.removeFromLeft(small ? 21 : 123);
        selector.setBounds(bar.removeFromLeft(juce::jmin(212,bar.getWidth())));
        for (juce::Component* c : std::initializer_list<juce::Component*>{&viewport,&less,&more}) c->setVisible(!minimised);
        if (minimised) return;
        column=juce::jlimit(76,156,getWidth()/4);
        less.setBounds(4,header,column/2-3,ruler-2);
        more.setBounds(4+column/2,header,column/2-3,ruler-2);
        viewport.setBounds(4,header+ruler,getWidth()-8,juce::jmax(1,getHeight()-header-ruler-AutomationPanel::grip));
        rowHeight=juce::jlimit(88,170,viewport.getHeight()/juce::jmax(1,int(rows.size())));
        const int height=rowHeight*int(rows.size());
        const int width=viewport.getWidth()-(height>viewport.getHeight() ? viewport.getScrollBarThickness() : 0);
        graphWidth=juce::jmax(1,width-column);
        body.setSize(width,height);
        int y=0;
        for (auto& row : rows)
        {
            row->setBounds(0,y,width,rowHeight);
            row->power.setBounds((column-54)/2,rowHeight-35,54,31);
            row->plot.setBounds(column,0,graphWidth,rowHeight);
            y+=rowHeight;
        }
        timeline();
    }

    void timeline()
    {
        if (minimised) return;
        lastScroll=owner.m_viewportScrollX;
        // A resized panel and the arranger have different visible widths.
        // Map their scroll extents so both reach the start and the last sample.
        rulerEnd=juce::jmax(0,owner.getWidth()-graphWidth);
        const int limit=juce::jmax(0,owner.getWidth()-owner.getViewportVisibleBounds().getWidth());
        offset=limit>0 ? juce::roundToInt(double(lastScroll)*rulerEnd/limit) : 0;
        pixels=owner.m_zoom.getPixelsPerSecond();
        bpm=owner.m_tempoBpm;
        for (auto& r : rows)
        {
            auto* editor=r->samples ? static_cast<juce::Component*>(r->samples.get()) : r->beats.get();
            editor->setBounds(-offset,0,owner.getWidth(),rowHeight);
        }
        updateWave();
        repaint();
    }

    void grid(juce::Graphics& g,juce::Rectangle<int> b,bool labels) const
    {
        if (!(pixels>0 && bpm>0)) return;
        double interval=pixels*60./bpm;
        if (!std::isfinite(interval) || interval<1.e-8) return;
        int stride=1;
        while (interval*stride<54 && stride<(1<<28)) stride*=2;
        const double step=interval*stride;
        const auto first=std::floor(offset/step);
        for (double i=first; i*step<double(offset)+b.getWidth(); ++i)
        {
            const int x=b.getX()+juce::roundToInt(i*step-offset);
            g.setColour(juce::Colour(0xff233247));
            g.drawVerticalLine(x,float(b.getY()),float(b.getBottom()));
            if (!labels) continue;
            g.setColour(juce::Colour(0xffbec5db));
            const double seconds=i*step/pixels;
            g.drawText(juce::String(seconds,step/pixels<1 ? 2 : 1)+"s",x+4,b.getY(),69,b.getHeight(),juce::Justification::centredLeft);
        }
    }

    void paint(juce::Graphics& g) override
    {
        auto b=getLocalBounds().toFloat().reduced(1.f);
        g.setColour(juce::Colour(0xff0b0e19));
        g.fillRoundedRectangle(b,10.f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff401839),0,0,juce::Colour(0xff142441),float(getWidth()),0,false));
        g.fillRoundedRectangle(b.withHeight(header-2.f),9.f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xffff258f),0,0,juce::Colour(0xff37ccff),float(getWidth()),0,false));
        g.drawRoundedRectangle(b,10.f,1.6f);
        g.setColour(juce::Colours::white);
        g.setFont(14.f);
        g.drawText(getWidth()<600 ? "::" : "::  AUTOMATION",8,0,119,header,juce::Justification::centredLeft);
        if (minimised) return;
        juce::Graphics::ScopedSaveState state(g);
        g.setColour(juce::Colour(0xffacb4d3));
        for (int d : {6,10,14})
            g.drawLine(float(getWidth()-d-4),float(getHeight()-4),float(getWidth()-4),float(getHeight()-4-d));
        juce::Rectangle<int> strip(4+column,header,graphWidth,ruler);
        g.reduceClipRegion(strip);
        grid(g,strip,true);
    }

    int lineX(int songX) const { return 4+column+songX-offset; }
    void paintOverChildren(juce::Graphics& g) override
    {
        if (minimised) return;
        const int x=lineX(owner.timeToScreenX(owner.m_playheadTimeSeconds));
        if (x<column+4 || x>=column+graphWidth+4) return;
        g.setColour(juce::Colour(0xffff207e));
        g.drawVerticalLine(x,float(header),float(viewport.getBottom()));
        juce::Path marker;
        marker.addTriangle(float(x-6),float(header),float(x+6),float(header),float(x),float(header+9));
        g.fillPath(marker);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const auto p=e.getEventRelativeTo(this).getPosition();
        down=e.getScreenPosition();
        drag=Action::idle;
        pressed.clear();
        if (p.y<header && !maximised) { initial=frame; drag=Action::move; }
        else if (minimised) return;
        else if (p.y<header+ruler && p.x>=column+4)
        { drag=Action::pan; panStart=offset; }
        else if (p.y>=getHeight()-AutomationPanel::grip && !maximised)
        { initial=frame; drag=Action::resize; }
        else for (auto& r : rows)
            if (r.get()==e.originalComponent || r->isParentOf(e.originalComponent))
            {
                active=r->key;
                body.repaint();
                if (p.x<column+4 && e.originalComponent!=&r->power)
                { drag=Action::scroll; panStart=viewport.getViewPositionY(); pressed=r->key; }
                break;
            }
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        const auto delta=e.getScreenPosition()-down;
        if (drag==Action::pan)
        {
            if (auto* vp=owner.findParentComponentOfClass<juce::Viewport>())
            {
                const auto end=juce::jmax(0,owner.getWidth()-vp->getViewWidth());
                const auto nextX=juce::jlimit(0,rulerEnd,panStart-delta.x);
                vp->setViewPosition(juce::roundToInt(double(nextX)*end/juce::jmax(1,rulerEnd)),vp->getViewPositionY());
            }
        }
        else if (drag==Action::scroll) viewport.setViewPosition(0,panStart-delta.y);
        else if (drag==Action::move || drag==Action::resize)
        {
            if (drag==Action::move)
            {
                request.x=initial.x+delta.x;
                request.y=initial.y+delta.y;
                request.width=initial.width;
                if (!minimised) request.height=initial.height;
                else if (request.height<=0) request.height=320;
            }
            else request={initial.x,initial.y,initial.width+delta.x,initial.height+delta.y};
            position();
        }
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        const auto action=drag;
        drag=Action::idle;
        if (dynamic_cast<RecordedAutomationLane*>(e.originalComponent)) owner.repaint();
        if (e.getDistanceFromDragStart()>5) return;
        if (action==Action::scroll && pressed.isNotEmpty() && owner.onLaneTarget)
        {
            owner.onLaneTarget(track);
            return;
        }
        if (action==Action::pan)
        {
            const auto t=owner.screenXToTime(offset+e.getEventRelativeTo(this).x-4-column);
            owner.setPlayheadPosition(t);
            if (owner.onPlayheadMoved) owner.onPlayheadMoved(t);
        }
    }
};
