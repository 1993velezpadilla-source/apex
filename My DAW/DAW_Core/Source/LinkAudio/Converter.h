#pragma once
#include "ConversionProgress.h"
#include <thread>

#if JUCE_ANDROID
#include <jni.h>
#include <juce_core/native/juce_JNIHelpers_android.h>
#endif

namespace DAW::LinkAudio {
#if JUCE_IOS
juce::String convertOnAppleMobile(const juce::String&, const juce::File&, Format);
#endif
inline juce::String convert(const juce::String& link,const juce::File& folder,Format format) {
    if (const auto result = folder.createDirectory(); result.failed()) return result.getErrorMessage();
   #if JUCE_ANDROID
    auto* env=juce::getEnv();
    const auto activity=juce::getMainActivity();
    if (!activity) return "Android activity unavailable.";
    const juce::LocalRef<jclass> cls(env->GetObjectClass(activity.get()));
    const auto method=env->GetMethodID(cls.get(),"generateLinkAudio","(Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;)Ljava/lang/String;");
    if (!method) {env->ExceptionClear(); return "The installed build is missing the media converter.";}
    const juce::LocalRef<jstring> result(static_cast<jstring>(env->CallObjectMethod(activity.get(),method,
        juce::javaString(link).get(),juce::javaString(folder.getFullPathName()).get(),
        juce::juceStringArrayToJava(encoderArguments(folder,format)).get())));
    if (env->ExceptionCheck()) {env->ExceptionClear();return "Android could not start the converter.";}
    return juce::juceString(env,result.get());
   #elif JUCE_IOS
    return convertOnAppleMobile(link,folder,format);
   #else
    const auto binary=juce::File::getSpecialLocation(juce::File::currentExecutableFile);
   #if JUCE_MAC
    const auto tools=binary.getParentDirectory().getSiblingFile("Resources").getChildFile("LinkTools");
   #else
    const auto tools=binary.getSiblingFile("LinkTools");
   #endif
    const auto program=[&](juce::String name) {
       #if JUCE_WINDOWS
        name+=".exe";
       #endif
        auto bundled=tools.getChildFile(name);
        return bundled.existsAsFile()?bundled.getFullPathName():name;
    };
    const auto run=[](const juce::StringArray& args,auto onLine,bool liveLines=false) {
        juce::ChildProcess process;
        if (!process.start(args,juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) return false;
        std::thread drain([&] {
            char bytes[2048]; std::string pending;
            // JUCE on Windows blocks until the entire requested byte count
            // arrives. Deliver even short extractor lines before download.
            const int readSize=liveLines ? 1 : int(sizeof(bytes));
            for (int n; (n=process.readProcessOutput(bytes,readSize))>0;) {
                pending.append(bytes,size_t(n));
                size_t end;
                while ((end=pending.find('\n'))!=std::string::npos) {
                    onLine(juce::String::fromUTF8(pending.data(),int(end)).trim());
                    pending.erase(0,end+1);
                }
                if (pending.size()>65536) pending.clear();
            }
        });
        const bool finished=process.waitForProcessToFinish(30*60*1000);
        if (!finished) process.kill();
        drain.join();
        return finished && process.getExitCode()==0;
    };
    const auto source=folder.getChildFile("source.media").getFullPathName();
    juce::StringArray extract {program("yt-dlp"),"--ignore-config","--no-playlist","--socket-timeout","25",
        "--retries","2","-N","4","--no-simulate","--print-to-file",metadataTemplate,
        folder.getChildFile("media.json").getFullPathName(),"-f","bestaudio/best","-o",source};
    const auto deno=program("deno");
    if (juce::File::isAbsolutePath(deno)) extract.addArray({"--js-runtimes","deno:"+deno});
    extract.addArray({"--",link});
    extract.insert(1,"--newline");
    extract.insert(1,"download:APEXDL %(progress._percent_str)s");
    extract.insert(1,"--progress-template");
    extract.insert(1,"--progress");
    int lastStep=0;
    if (!run(extract,[&](const juce::String& line) {
            if (line.startsWith("APEXDL ") && line.endsWithChar('%'))
                folder.getChildFile("download.pct").replaceWithText(line.substring(7).trim());
            else if (const auto step=readingStep(line); step>lastStep) {
                lastStep=step;
                folder.getChildFile("reading.step").replaceWithText(juce::String(step));
            }
        },true)) return "Could not download audio. Check the link and connection.";
    auto arguments=encoderArguments(folder,format);
    auto codec=readMetadata(folder).getProperty("acodec","").toString();
    if ((format==Format::mp3 && codec=="mp3") || ((format==Format::m4a || format==Format::aac) && (codec=="aac" || codec.startsWith("mp4a.40.")))
        || (format==Format::opus && codec=="opus") || (format==Format::ogg && codec=="vorbis") || (format==Format::flac && codec=="flac")) {
        const int encoder=arguments.indexOf("-codec:a")+1;
        arguments.set(encoder,"copy");
        if (*info(format).option) arguments.removeRange(encoder+1,2);
    }
    arguments.insert(0,program("ffmpeg"));
    if (!run(arguments,[&](const juce::String& line) {
            if (line.startsWith("Duration:")) folder.getChildFile("encode.log").replaceWithText(line);
        })) return "Could not encode the audio as "+juce::String(info(format).label)+".";
    return {};
   #endif
}
}
