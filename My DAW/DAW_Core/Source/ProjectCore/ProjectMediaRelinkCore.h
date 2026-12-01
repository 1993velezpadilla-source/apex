#pragma once
#include <JuceHeader.h>
#include <array>
#include <cstdint>
#include <map>

namespace DAW
{
// Conservative project-folder relocation. No basename search or arbitrary
// substitute audio. Fingerprints detect accidental mismatches, not malicious
// forgery; they are non-cryptographic full-file checksums.
struct ProjectMediaRelinkCore final
{
    static constexpr juce::int64 maxFileBytes=256ll*1024*1024;
    static constexpr juce::int64 maxCaptureBytes=512ll*1024*1024;

    static juce::String fingerprint(const juce::File& file)
    {
        const auto size=file.getSize();
        if(!file.existsAsFile() || size<=0 || size>maxFileBytes) return {};
        const auto modified=file.getLastModificationTime();
        auto stream=file.createInputStream();
        if(!stream) return {};
        std::array<unsigned char,32768> bytes{};
        std::uint64_t first=14695981039346656037ull, second=0x9e3779b97f4a7c15ull;
        juce::int64 total=0;
        while(total<size)
        {
            const int request=(int)juce::jmin<juce::int64>(size-total,(juce::int64)bytes.size());
            const int got=stream->read(bytes.data(),request);
            if(got<=0) return {};
            for(int i=0;i<got;++i)
            {
                first=(first^bytes[(size_t)i])*1099511628211ull;
                second^=std::uint64_t(bytes[(size_t)i])+0x9e3779b97f4a7c15ull+(second<<6)+(second>>2);
            }
            total+=got;
        }
        if(file.getSize()!=size || file.getLastModificationTime()!=modified) return {};
        return juce::String(size)+":"+juce::String::toHexString((juce::int64)first)
            +":"+juce::String::toHexString((juce::int64)second);
    }

    // Explicit save only: bounded I/O, one checksum per distinct local
    // source even when hundreds of loop takes refer to the same WAV.
    static void capture(juce::ValueTree& project,const juce::File& directory)
    {
        auto old=project.getChildWithName("MediaRelink");
        if(old.isValid()) project.removeChild(old,nullptr);
        juce::ValueTree manifest("MediaRelink");
        auto clips=project.getChildWithName("Clips");
        std::map<juce::String,bool> seen;
        juce::int64 budget=maxCaptureBytes;
        for(int i=0;i<clips.getNumChildren();++i)
        {
            auto clip=clips.getChild(i);
            const auto path=clip.getProperty("sourceFile").toString();
            if(!clip.hasType("AudioClip") || path.isEmpty()
                || !juce::File::isAbsolutePath(path) || !seen.emplace(path,true).second) continue;
            const juce::File file(path);
            if(!file.isAChildOf(directory) || !file.existsAsFile()
                || file.getSize()<=0 || file.getSize()>maxFileBytes || file.getSize()>budget) continue;
            budget-=file.getSize();
            const auto hash=fingerprint(file);
            if(hash.isEmpty()) continue;
            juce::ValueTree item("Media");
            item.setProperty("original",path,nullptr);
            item.setProperty("relative",file.getRelativePathFrom(directory),nullptr);
            item.setProperty("fingerprint",hash,nullptr);
            manifest.addChild(item,-1,nullptr);
        }
        if(manifest.getNumChildren()>0) project.addChild(manifest,-1,nullptr);
    }

    // Operate only on the parsed project snapshot before restoring any live
    // clip or tuning state. Existing sources always take precedence.
    static int relink(juce::ValueTree& project,const juce::File& directory)
    {
        const auto manifest=project.getChildWithName("MediaRelink");
        std::map<juce::String,juce::String> replacements;
        std::map<juce::String,bool> seen;
        juce::int64 budget=maxCaptureBytes;
        for(int i=0;i<manifest.getNumChildren();++i)
        {
            const auto item=manifest.getChild(i);
            const auto original=item.getProperty("original").toString();
            const auto relative=item.getProperty("relative").toString();
            const auto hash=item.getProperty("fingerprint").toString();
            if(!item.hasType("Media") || original.isEmpty() || relative.isEmpty() || hash.isEmpty()
                || !juce::File::isAbsolutePath(original) || juce::File::isAbsolutePath(relative)
                || !seen.emplace(original,true).second || juce::File(original).existsAsFile()) continue;
            const auto candidate=directory.getChildFile(relative);
            if(!candidate.isAChildOf(directory) || !candidate.existsAsFile()
                || candidate.getSize()<=0 || candidate.getSize()>maxFileBytes
                || candidate.getSize()>budget) continue;
            budget-=candidate.getSize();
            if(fingerprint(candidate)==hash)
                replacements.emplace(original,candidate.getFullPathName());
        }
        int count=0;
        auto clips=project.getChildWithName("Clips");
        for(int i=0;i<clips.getNumChildren();++i)
        {
            auto clip=clips.getChild(i);
            if(!clip.hasType("AudioClip")) continue;
            const auto original=clip.getProperty("sourceFile").toString();
            auto found=replacements.find(original);
            if(found==replacements.end()) continue;
            clip.setProperty("sourceFile",found->second,nullptr);
            // The tuning state has its own persisted source path. Update
            // only when it referred to this exact same original recording.
            auto tune=clip.getChildWithName("ApexTuneClipState");
            if(tune.isValid() && tune.getProperty("sourceFile").toString()==original)
                tune.setProperty("sourceFile",found->second,nullptr);
            ++count;
        }
        return count;
    }
};
} // namespace DAW
