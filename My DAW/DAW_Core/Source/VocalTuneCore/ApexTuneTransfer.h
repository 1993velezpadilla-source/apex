#pragma once
#include "ApexTuneTransferState.h"
#include "ApexTuneProcessor.h"
#include "ApexTuneSessionCore.h"
#include "ApexTuneSourceScan.h"
#include "../UICore/GraphicsQuality.h"
#include "../PluginHostCore/ApexLitePluginPaint.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace apex::vocaltune
{
// Transfer is the VST3's source provider. The processor owns the take and
// the worker, never the transient editor window. No host file path is needed.
class Transfer final : public ApexTuneProcessor, private juce::AsyncUpdater
{
    using Audio = transfer::Audio;
    using Capture = transfer::Capture;
    using Scan = ApexTuneSourceScan;
    using Clock = std::chrono::steady_clock;
    using Lock = std::lock_guard<std::mutex>;

public:
    explicit Transfer(std::unique_ptr<juce::Component> region)
        : regionView_(std::move(region))
    {
        // Clip mode never creates a second worker or captures the track mix.
        // IntegrationCore owns region rendering, persistence and playback.
        if (!regionView_) worker_ = std::thread([this] { run(); });
    }

    ~Transfer() override
    {
        {
            Lock guard(mutex_);
            quitting_ = true;
            if (cancel_) cancel_->store(true);
        }
        wake_.notify_one();
        if (worker_.joinable()) worker_.join();
        cancelPendingUpdate();
    }

    void prepareToPlay(double rate, int) override
    {
        armed_.store(nullptr);
        playback_.reset();
        rate_.store(transfer::validRate(rate) ? rate : 0.);
        position_.store(noPosition);
    }

    void releaseResources() override
    {
        armed_.store(nullptr);
        rate_.store(0.);
        position_.store(noPosition);
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        const int frames = buffer.getNumSamples();
        if (frames <= 0 || buffer.getNumChannels() == 0) return;
        const double rate = rate_.load();
        std::int64_t time = noPosition;
        bool playing = false;
        if (auto* playhead = getPlayHead())
            if (const auto info = playhead->getPosition())
            {
                playing = info->getIsPlaying();
                if (const auto sample = info->getTimeInSamples()) time = *sample;
                else if (const auto seconds = info->getTimeInSeconds())
                {
                    const double sampleTime = *seconds * rate;
                    if (std::abs(sampleTime) < transfer::maxPosition)
                        time = static_cast<std::int64_t>(std::llround(sampleTime));
                }
            }
        time = sliceClock.position(time);
        position_.store(time);
        // Sequentially consistent entry precedes both pointer loads. The
        // worker reclaims retired objects only after seeing zero readers
        // following unpublication. No shared_ptr or last-owner release here.
        readers_.fetch_add(1);
        if (auto* input = armed_.load())
        {
            playback_.reset();
            if (!input->append(buffer.getReadPointer(0),
                               buffer.getNumChannels() > 1 ? buffer.getReadPointer(1) : nullptr,
                               frames, time, playing && !isNonRealtime(), rate))
                armed_.store(nullptr);
        }
        else if (playing || isNonRealtime())
        {
            const auto* output = bypassed_.load() ? nullptr : live_.load();
            playback_.process(output, buffer.getWritePointer(0),
                              buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : nullptr,
                              frames, time, rate, isNonRealtime());
        }
        else playback_.reset();
        readers_.fetch_sub(1);
    }

    void getStateInformation(juce::MemoryBlock& block) override
    {
        transfer::State snapshot;
        {
            Lock guard(mutex_);
            snapshot = state_.forSave(capture_.get());
        }
        snapshot.write(block);
    }

    void setStateInformation(const void* data, int size) override
    {
        transfer::State restored;
        if (!transfer::State::read(data, size, restored)) return;
        Lock guard(mutex_);
        armed_.store(nullptr);
        if (capture_) capture_->discarded = true;
        replace(std::move(restored));
    }

    std::unique_ptr<juce::Component> createView() override;

private:
    static constexpr std::int64_t noPosition = transfer::maxPosition;
    static_assert(std::atomic<int>::is_always_lock_free && std::atomic<double>::is_always_lock_free
                  && std::atomic<bool>::is_always_lock_free && std::atomic<std::int64_t>::is_always_lock_free
                  && std::atomic<Capture*>::is_always_lock_free && std::atomic<const Audio*>::is_always_lock_free);
    transfer::Playback playback_;
    std::atomic<double> rate_{0.};
    std::atomic<std::int64_t> position_{noPosition};
    std::atomic<int> readers_{0};
    std::atomic<Capture*> armed_{nullptr};
    std::atomic<const Audio*> live_{nullptr};
    std::atomic<bool> bypassed_{false};

    std::mutex mutex_;
    std::condition_variable wake_;
    std::unique_ptr<Capture> capture_;
    transfer::State state_;
    Scan::Ptr scan_;
    std::vector<std::shared_ptr<const Audio>> retired_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::uint64_t revision_ = 0;
    Clock::time_point due_{};
    bool quitting_ = false, queued_ = false, busy_ = false;
    juce::String message_;
    std::unique_ptr<juce::Component> regionView_;
    std::thread worker_; // Construct after everything touched by run().

    void handleAsyncUpdate() override
    {
        if (onNativeEdit) onNativeEdit(this);
        updateHostDisplay(juce::AudioProcessorListener::ChangeDetails{}.withNonParameterStateChanged(true));
    }

    // All control mutations below are serialized by mutex_.
    void publish(std::shared_ptr<const Audio> output)
    {
        if (state_.correction) retired_.push_back(std::move(state_.correction));
        state_.correction = std::move(output);
        live_.store(state_.correction.get());
        wake_.notify_one();
    }

    void replace(transfer::State next)
    {
        ++revision_;
        if (cancel_) cancel_->store(true);
        scan_.reset();
        publish(nullptr);
        state_ = std::move(next);
        bypassed_.store(state_.edit.bypassed || state_.edit.useOriginalAudio);
        live_.store(state_.correction.get());
        queued_ = state_.source != nullptr;
        message_.clear();
        due_ = Clock::now();
        wake_.notify_one();
    }

    void toggleCapture()
    {
        Lock guard(mutex_);
        if (capture_)
        {
            armed_.store(nullptr);
            wake_.notify_one();
            return;
        }
        const double rate = rate_.load();
        if (busy_ || queued_ || !transfer::validRate(rate)) return;
        capture_ = std::make_unique<Capture>(rate);
        message_.clear();
        armed_.store(capture_.get());
        wake_.notify_one();
    }

    void finishCapture()
    {
        auto done = std::move(capture_);
        if (done->discarded) return;
        const int count = done->count.load();
        if (count < 2048)
        {
            message_ = "Transfer too short. Play a longer passage.";
            return;
        }
        done->audio.samples.resize(static_cast<size_t>(count));
        replace(transfer::State::fromTake(std::make_shared<Audio>(std::move(done->audio))));
        triggerAsyncUpdate();
    }

    void run()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        while (!quitting_)
        {
            // Do not wake or signal an OS primitive in the audio callback.
            if (capture_ && !armed_.load() && readers_.load() == 0) finishCapture();
            if (!retired_.empty() && readers_.load() == 0) retired_.clear();
            if (!queued_)
            {
                if (capture_ || !retired_.empty()) wake_.wait_for(lock, std::chrono::milliseconds(32));
                else wake_.wait(lock);
                continue;
            }
            const auto deadline = due_;
            if (Clock::now() < deadline) { wake_.wait_until(lock, deadline); continue; }
            queued_ = false;
            busy_ = true;
            const auto revision = revision_;
            const auto work = state_;
            const auto& source = *work.source;
            auto analysis = scan_;
            const auto cancel = cancel_ = std::make_shared<std::atomic<bool>>(false);
            lock.unlock();

            std::shared_ptr<Audio> output;
            juce::String error;
            try
            {
                if (!analysis)
                    analysis = Scan::acquire({}, source.samples, source.rate, {}, cancel.get());
                if (analysis && !cancel->load() && !work.edit.useOriginalAudio && !work.correction)
                {
                    auto result = renderRegion(source.samples.data(), static_cast<int>(source.samples.size()),
                        source.rate, analysis->analysis, work.edit.notes, analysis->sibilants);
                    if (!result.success || result.audio.size() != source.samples.size())
                        error = "Render failed. Dry audio is active.";
                    else
                    {
                        for (size_t i = 0; i < result.audio.size(); ++i)
                        {
                            result.audio[i] -= source.samples[i];
                            if (!std::isfinite(result.audio[i])) { error = "Invalid render. Dry audio is active."; break; }
                        }
                        if (error.isEmpty())
                            output = std::make_shared<Audio>(Audio{source.rate, source.start, std::move(result.audio)});
                    }
                }
            }
            catch (...) { error = "Vocal analysis or rendering failed."; }

            lock.lock();
            busy_ = false;
            if (quitting_ || revision != revision_) continue;
            message_ = error;
            if (!analysis) continue;
            scan_ = std::move(analysis);
            if (!state_.edit.analyzed)
            {
                state_.edit.notes = scan_->originalNotes;
                state_.edit.analyzed = true;
                ++state_.edit.analysisVersion;
            }
            if (output) publish(std::move(output));
        }
    }

    enum class Edit { notes, renderNow, bypass, scale };
    void edit(const Audio* source, const ApexTuneClipState& state, Edit action)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (state_.source.get() != source || !scan_ || capture_) return;
        state_.edit = state;
        bypassed_.store(state.bypassed || state.useOriginalAudio);
        if (action == Edit::notes || action == Edit::renderNow)
        {
            ++revision_;
            publish(nullptr);
            queued_ = !state.useOriginalAudio;
            due_ = Clock::now() + std::chrono::milliseconds(action == Edit::notes ? 250 : 0);
            message_.clear();
            wake_.notify_one();
        }
        lock.unlock();
        // This edit originated in the UI. A save or project switch can be
        // the very next message, so do not defer APEX's dirty flag.
        if (onNativeEdit) onNativeEdit(this);
        else triggerAsyncUpdate();
    }

    class View final : public juce::Component, private juce::Timer
    {
    public:
        explicit View(Transfer& owner) : owner_(owner)
        {
            addAndMakeVisible(button_);
            addAndMakeVisible(status_);
            status_.setColour(juce::Label::textColourId, juce::Colour(0xffced9e7));
            button_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xffa21556));
            button_.onClick = [this]
            {
                if (source_ && !recording_ && Clock::now() >= confirmUntil_)
                    confirmUntil_ = Clock::now() + std::chrono::seconds(4);
                else
                {
                    confirmUntil_ = {};
                    owner_.toggleCapture();
                }
                timerCallback();
            };
            timerCallback();
            startTimerHz(12);
        }

        ~View() override { stopTimer(); }

        void resized() override
        {
            auto area = getLocalBounds();
            auto header = area.removeFromTop(38).reduced(5, 3);
            button_.setBounds(header.removeFromLeft(110));
            status_.setBounds(header);
            if (session_) session_->getEditor().setBounds(area);
        }

        void paint(juce::Graphics& g) override
        {
            const bool lite = ::DAW::graphics::isLite();
            g.fillAll(lite ? ::APEX::LitePluginPaint::canvas : juce::Colour(0xff0c1019));
            if (lite)
            {
                g.setColour(::APEX::LitePluginPaint::panel);
                g.fillRect(getLocalBounds().removeFromTop(38));
            }
            if (session_) return;
            auto area = getLocalBounds().withTrimmedTop(38).reduced(14, 4);
            g.setColour(juce::Colour(0xffeff5ff));
            g.setFont(juce::FontOptions(18.f, juce::Font::bold));
            g.drawText("APEX Vocal Tune", area.removeFromTop(area.getHeight()/2),
                       juce::Justification::centredBottom);
            g.setColour(juce::Colour(0xffb2c3d9));
            g.setFont(juce::FontOptions(14.f));
            g.drawFittedText("Press Transfer and play the vocal in your DAW.\nStop playback or press Finish to edit the notes.",
                             area.reduced(2, 5), juce::Justification::centredTop, 3);
        }

    private:
        Transfer& owner_;
        std::shared_ptr<const Audio> source_;
        std::unique_ptr<ApexTuneSessionCore> session_;
        juce::TextButton button_;
        juce::Label status_;
        Clock::time_point confirmUntil_{};
        bool recording_ = false;

        void showSession(const Scan::Ptr& scan, ApexTuneClipState state)
        {
            session_ = std::make_unique<ApexTuneSessionCore>("Transfer", juce::File{}, source_->samples,
                source_->rate, std::shared_ptr<const ApexTuneAnalysis>(scan, &scan->analysis),
                std::shared_ptr<const std::vector<ApexSibilantRegion>>(scan, &scan->sibilants), std::move(state));
            auto& editor = session_->getEditor();
            editor.setHostTransportOnly(true);
            editor.setOriginalNotes(scan->originalNotes);
            editor.setBypassed(session_->getState().bypassed);
            editor.setTransportPositionProvider([this]() -> std::int64_t
            {
                const auto time = owner_.position_.load();
                const auto rate = owner_.rate_.load();
                if (!transfer::validPosition(time) || !transfer::validRate(rate)) return -1;
                const auto pos = static_cast<double>(time) * (source_->rate / rate) - static_cast<double>(source_->start);
                return pos < 0. || pos >= static_cast<double>(source_->samples.size())
                    ? -1 : static_cast<std::int64_t>(pos);
            });
            session_->onStateModified = [this](auto& s) { owner_.edit(source_.get(), s.getState(), Edit::notes); };
            session_->onRenderRequested = [this](auto& s) { owner_.edit(source_.get(), s.getState(), Edit::renderNow); };
            session_->onBypassChanged = [this](auto& s, bool bypass)
            {
                s.getMutableState().bypassed = bypass;
                s.getEditor().setBypassed(bypass);
                owner_.edit(source_.get(), s.getState(), Edit::bypass);
            };
            editor.onScaleMetadataChanged = [this](bool dirty)
            {
                if (dirty) owner_.edit(source_.get(), session_->getState(), Edit::scale);
            };
            addAndMakeVisible(editor);
            resized();
            repaint();
        }

        void timerCallback() override
        {
            std::shared_ptr<const Audio> source;
            Scan::Ptr scan;
            ApexTuneClipState state;
            juce::String text;
            bool busy = false;
            const auto rate = owner_.rate_.load();
            {
                Lock guard(owner_.mutex_);
                source = owner_.state_.source;
                scan = owner_.scan_;
                if (source && scan && (source_ != source || !session_)) state = owner_.state_.edit;
                recording_ = owner_.capture_ && !owner_.capture_->discarded;
                busy = owner_.busy_ || owner_.queued_;
                if (recording_)
                {
                    const auto& capture = *owner_.capture_;
                    const auto n = capture.count.load();
                    if (n) text = "Transferring  " + juce::String(n / capture.audio.rate, 1)
                                 + " / " + juce::String(static_cast<int>(capture.audio.samples.size() / capture.audio.rate)) + " s";
                    else if (!transfer::validPosition(owner_.position_.load())) text = "Waiting for host timeline";
                    else text = "Play the vocal in your DAW";
                }
                else if (busy) text = scan ? "Rendering edits..." : "Detecting notes...";
                else if (owner_.message_.isNotEmpty()) text = owner_.message_;
                else if (!transfer::validRate(rate)) text = "Waiting for host audio";
                else if (source && scan) text = owner_.state_.edit.bypassed ? "Bypassed"
                    : juce::String(static_cast<int>(owner_.state_.edit.notes.size())) + " notes  |  "
                        + juce::String(static_cast<double>(source->samples.size()) / source->rate, 1) + " s";
                else text = "Host transport  |  Mono or stereo vocal";
            }
            if (source != source_)
            {
                session_.reset();
                source_ = std::move(source);
                confirmUntil_ = {};
                repaint();
            }
            if (source_ && scan && !session_) showSession(scan, std::move(state));
            if (session_)
            {
                session_->getEditor().setEnabled(!recording_);
                session_->getEditor().setRenderInProgress(busy);
            }
            const bool confirming = Clock::now() < confirmUntil_;
            button_.setButtonText(recording_ ? "Finish" : confirming ? "Replace take?" : "Transfer");
            button_.setEnabled(recording_ || (!busy && transfer::validRate(rate)));
            status_.setText(confirming ? "Press again to replace this take and its edits" : text, juce::dontSendNotification);
        }
    };
};

inline std::unique_ptr<juce::Component> Transfer::createView()
{
    if (regionView_) return std::move(regionView_);
    if (!worker_.joinable()) return {};
    return std::make_unique<View>(*this);
}
}
