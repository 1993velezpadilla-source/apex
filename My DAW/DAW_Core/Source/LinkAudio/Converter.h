#pragma once
#include "OutputFormat.h"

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
    auto arguments=encoderArguments(folder,format);
    arguments.insert(0,program("ffmpeg"));
    if (!run(arguments)) return "Could not encode the audio as "+juce::String(info(format).label)+".";
    return {};
   #endif
}
}
