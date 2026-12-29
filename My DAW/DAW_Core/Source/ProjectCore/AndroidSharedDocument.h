#pragma once
#include "../DeviceCore/AndroidJni.h"

#if JUCE_ANDROID
namespace juce
{
// Same JUCE 8.0.12 stream adapter used by juce_graphics on Android.
// APEX's document stream patch normalizes Java EOF while preserving errors.
std::unique_ptr<InputStream> makeAndroidInputStreamWrapper(LocalRef<jobject>);
}

namespace DAW::AndroidSharedDocument
{
// FileProvider URIs have a read grant but are not DocumentsContract URLs.
// Open the granted stream directly. Never interpret a provider's _data
// column as a local path or grant it access to an existing destination.
inline std::unique_ptr<juce::InputStream> open(const juce::URL& url)
{
    if (url.getScheme() != "content") return {};
    auto* env = juce::getEnv();
    const juce::LocalRef<jobject> uri(env->CallStaticObjectMethod(juce::AndroidUri,
        juce::AndroidUri.parse, juce::javaString(url.toString(true)).get()));
    if (juce::jniCheckHasExceptionOccurredAndClear() || !uri) return {};
    const juce::LocalRef<jobject> resolver(env->CallObjectMethod(juce::getAppContext().get(),
        juce::AndroidContext.getContentResolver));
    if (juce::jniCheckHasExceptionOccurredAndClear() || !resolver) return {};
    const juce::LocalRef<jclass> type(env->GetObjectClass(resolver.get()));
    const auto method = env->GetMethodID(type.get(), "openInputStream", "(Landroid/net/Uri;)Ljava/io/InputStream;");
    if (juce::jniCheckHasExceptionOccurredAndClear() || !method) return {};
    juce::LocalRef<jobject> stream(env->CallObjectMethod(resolver.get(), method, uri.get()));
    if (juce::jniCheckHasExceptionOccurredAndClear() || !stream) return {};
    return juce::makeAndroidInputStreamWrapper(std::move(stream));
}
}
#endif
