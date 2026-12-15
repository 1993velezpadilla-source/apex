#pragma once
#include "../../Source/ProjectCore/PortableProjectCore.h"
#include <stdexcept>

namespace TransferSession
{
inline void check(bool ok, const juce::String& error)
{
    if (!ok) throw std::runtime_error(error.toStdString());
}

// A deterministic mono PCM WAV spanning several provider read buffers.
inline juce::MemoryBlock voice()
{
    constexpr int samples = 72000;
    juce::MemoryOutputStream out;
    out.write("RIFF", 4); out.writeInt(36 + samples * 2); out.write("WAVEfmt ", 8);
    out.writeInt(16); out.writeShort(1); out.writeShort(1); out.writeInt(48000);
    out.writeInt(96000); out.writeShort(2); out.writeShort(16);
    out.write("data", 4); out.writeInt(samples * 2);
    for (int i = 0; i < samples; ++i) out.writeShort(static_cast<short>((i % 256 - 128) * 128));
    return out.getMemoryBlock();
}

inline void produce(const juce::File& output)
{
    juce::TemporaryFile source(".wav");
    const auto pcm = voice();
    check(source.getFile().replaceWithData(pcm.getData(), pcm.getSize()), "Could not create source WAV");
    juce::ValueTree project("DAWProject"), clip("AudioClip"), automation("Automation"), plugin("Plugin");
    clip.setProperty("sourceFile", source.getFile().getFullPathName(), nullptr);
    clip.setProperty("startPosition", 96000, nullptr);
    automation.setProperty("target", "track.volume", nullptr);
    plugin.setProperty("data", "CQACCn8=", nullptr);
    for (const auto& child : {clip, automation, plugin}) project.addChild(child, -1, nullptr);
    juce::String error;
    check(DAW::PortableProjectCore::pack(project, output, error), error);
}

inline void receive(const juce::File& input, const juce::File& output)
{
    juce::TemporaryFile extraction;
    juce::String error;
    juce::File project;
    check(DAW::PortableProjectCore::unpack(input, extraction.getFile(), project, error), error);
    auto xml = juce::XmlDocument::parse(project);
    check(xml != nullptr, "Received project XML did not parse");
    const auto state = juce::ValueTree::fromXml(*xml);
    const auto clip = state.getChildWithName("AudioClip");
    const juce::File media(clip["sourceFile"].toString());
    juce::MemoryBlock bytes;
    check(media.isAChildOf(extraction.getFile()) && media.loadFileAsData(bytes) && bytes == voice(), "Transferred WAV differs");
    check(int(clip["startPosition"]) == 96000 && state.getChildWithName("Automation")["target"].toString() == "track.volume"
        && state.getChildWithName("Plugin")["data"].toString() == "CQACCn8=", "Transferred project settings differ");
    check(DAW::PortableProjectCore::pack(state, output, error), error);
}
}
