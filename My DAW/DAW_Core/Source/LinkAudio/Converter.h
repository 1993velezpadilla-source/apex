#pragma once
#include <JuceHeader.h>

#if JUCE_ANDROID
#include <jni.h>
#include <juce_core/native/juce_JNIHelpers_android.h>
#endif

namespace DAW::LinkAudio {
#if JUCE_IOS
juce::String convertOnAppleMobile(const juce::String&, const juce::File&);
#endif
inline juce::String convert(const juce::String& link,const juce::File& folder) {
    if (const auto result = folder.createDirectory(); result.failed()) return result.getErrorMessage();
   #if JUCE_ANDROID
    auto* env=juce::getEnv();
    const auto activity=juce::getMainActivity();
    if (!activity) return "Android activity unavailable.";
    const juce::LocalRef<jclass> cls(env->GetObjectClass(activity.get()));
    const auto method=env->GetMethodID(cls.get(),"generateLinkMp3","(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
    if (!method) {env->ExceptionClear(); return "The installed build is missing the media converter.";}
    const juce::LocalRef<jstring> result(static_cast<jstring>(env->CallObjectMethod(activity.get(),method,
        juce::javaString(link).get(),juce::javaString(folder.getFullPathName()).get())));
    if (env->ExceptionCheck()) {env->ExceptionClear();return "Android could not start the converter.";}
    return juce::juceString(env,result.get());
   #elif JUCE_IOS
    return convertOnAppleMobile(link,folder);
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
    const auto run=[](const juce::StringArray& args) {
        juce::ChildProcess process;
        if (!process.start(args,0)) return false;
        if (!process.waitForProcessToFinish(30*60*1000)) {process.kill();return false;}
        return process.getExitCode()==0;
    };
    const auto source=folder.getChildFile("source.media").getFullPathName();
    juce::StringArray extract {program("yt-dlp"),"--ignore-config","--no-playlist","--socket-timeout","25",
        "--retries","2","--no-progress","-f","bestaudio/best","-o",source};
    const auto deno=program("deno");
    if (juce::File::isAbsolutePath(deno)) extract.addArray({"--js-runtimes","deno:"+deno});
    extract.addArray({"--",link});
    if (!run(extract)) return "Could not download audio. Check the link and connection.";
    if (!run({program("ffmpeg"),"-nostdin","-loglevel","error","-i",source,"-vn","-map","0:a:0",
            "-codec:a","libmp3lame","-q:a","2",folder.getChildFile("APEX Audio.mp3").getFullPathName()}))
        return "Could not encode the downloaded audio as MP3.";
    return {};
   #endif
}
}
