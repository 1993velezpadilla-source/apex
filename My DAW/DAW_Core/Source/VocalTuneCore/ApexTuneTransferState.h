#pragma once
#include "ApexTuneTransferAudio.h"
#include "ApexTuneProjectStateCore.h"

namespace apex::vocaltune::transfer
{
// Owned by the control thread. Immutable PCM can be serialized without
// holding the editor lock. A valid cached correction makes a saved project
// audible on its first block even if no editor opens during offline bounce.
struct State
{
    std::shared_ptr<const Audio> source;
    std::shared_ptr<const Audio> correction;
    ApexTuneClipState edit;

    static constexpr int magic = 0x41565431; // AVT1
    static constexpr int maxMetadata = 16 * 1024 * 1024;

    static State fromTake(std::shared_ptr<const Audio> take)
    {
        State next;
        next.source = std::move(take);
        next.edit.clipId = "Transfer";
        next.edit.followProjectScale = false;
        next.edit.useOriginalAudio = true;
        return next;
    }

    // Called under the owner's control mutex. The callback only appends to
    // the unpublished suffix. An acquire pairs with Capture's release store.
    State forSave(const Capture* active) const
    {
        if (!active || active->discarded) return *this;
        const int length = active->count.load(std::memory_order_acquire);
        if (length < 2048) return *this;
        const auto& audio = active->audio;
        auto copy = std::make_shared<Audio>();
        copy->rate = audio.rate;
        copy->start = audio.start;
        copy->samples.assign(audio.samples.data(), audio.samples.data() + length);
        return fromTake(std::move(copy));
    }

    void write(juce::MemoryBlock& dest) const
    {
        juce::MemoryOutputStream out(dest, false);
        out.writeInt(magic);
        out.writeInt(source ? static_cast<int>(source->samples.size()) : 0);
        if (!source) return;
        const auto xml = ApexTuneProjectStateCore::toXmlString(edit);
        const auto length = xml.getNumBytesAsUTF8();
        out.writeDouble(source->rate);
        out.writeInt64(source->start);
        out.writeInt(static_cast<int>(length));
        out.writeInt(correction ? 1 : 0);
        out.write(xml.toRawUTF8(), length);
        // The Windows VST3 stores little-endian float32 PCM.
        out.write(source->samples.data(), source->samples.size() * sizeof(float));
        if (correction) out.write(correction->samples.data(), correction->samples.size() * sizeof(float));
    }

    static bool read(const void* data, int bytes, State& result)
    {
        if (!data || bytes < 8) return false;
        juce::MemoryInputStream in(data, static_cast<size_t>(bytes), false);
        if (in.readInt() != magic) return false;
        const int count = in.readInt();
        if (count == 0 && bytes == 8) { result = {}; return true; }
        const double rate = in.readDouble();
        const auto start = in.readInt64();
        const int length = in.readInt();
        const int cached = in.readInt();
        if (count < 2048 || count > capacity(rate) || !validPosition(start)
            || length <= 0 || length > maxMetadata || (cached != 0 && cached != 1)
            || in.getNumBytesRemaining() != length + count * 4 * (1 + cached)) return false;

        State next;
        const auto xml = juce::String::fromUTF8(static_cast<const char*>(data) + in.getPosition(), length);
        in.skipNextBytes(length);
        if (!ApexTuneProjectStateCore::fromXmlString(xml, next.edit)
            || next.edit.clipId != "Transfer" || next.edit.alternate || next.edit.sourceFile != juce::File()
            || next.edit.renderVersion < 0 || next.edit.renderVersion > 1000000000) return false;
        for (const auto& n : next.edit.notes)
        {
            if (n.startSample < 0 || n.endSample > count || n.endSample <= n.startSample) return false;
            for (float x : { n.detectedMidi, n.targetMidi, n.centsOffset, n.gainDb, n.correctionAmount,
                             n.driftAmount, n.modulationAmount, n.formantShift })
                if (!std::isfinite(x) || std::abs(x) > 10000.f) return false;
        }
        const auto load = [&](std::shared_ptr<const Audio>& destination)
        {
            auto audio = std::make_shared<Audio>();
            audio->rate = rate;
            audio->start = start;
            audio->samples.resize(static_cast<size_t>(count));
            if (in.read(audio->samples.data(), count * 4) != count * 4) return false;
            for (float sample : audio->samples)
                if (!std::isfinite(sample)) return false;
            destination = std::move(audio);
            return true;
        };
        if (!load(next.source) || (cached && !load(next.correction))) return false;
        result = std::move(next);
        return true;
    }
};
}
