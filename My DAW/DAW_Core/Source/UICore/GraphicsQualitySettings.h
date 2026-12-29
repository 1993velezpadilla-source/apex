#pragma once
#include "GraphicsQuality.h"
#include <juce_data_structures/juce_data_structures.h>
#if JUCE_ANDROID
 #include "../DeviceCore/AndroidJni.h"
 #if defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
  namespace juce { bool apexAndroidLowMemoryGraphicsEnabled() noexcept; }
 #endif
#endif

namespace DAW::graphics
{
    // Read on launch and write only on explicit changes from Settings. This file
    // belongs to the device, never to a project, template or audio configuration.
    inline juce::PropertiesFile::Options settingsOptions()
    {
        juce::PropertiesFile::Options options;
        options.applicationName = "APEX Graphics";
        options.folderName = "APEX";
        options.filenameSuffix = "settings";
        options.osxLibrarySubFolder = "Application Support";
        options.storageFormat = juce::PropertiesFile::storeAsXML;
        return options;
    }

   #if JUCE_ANDROID
    // Only read the public model. Never collect a serial or other identifier.
    inline juce::String readModel()
    {
        auto* env = juce::getEnv();
        if (env == nullptr || env->ExceptionCheck()) return {};
        const auto failed = [env]
        {
            if (!env->ExceptionCheck()) return false;
            env->ExceptionClear();
            return true;
        };
        juce::LocalRef<jclass> build (env->FindClass ("android/os/Build"));
        if (failed() || !build.get()) return {};
        const auto field = env->GetStaticFieldID (build.get(), "MODEL", "Ljava/lang/String;");
        if (failed() || !field) return {};
        juce::LocalRef<jstring> model (static_cast<jstring> (env->GetStaticObjectField (build.get(), field)));
        if (failed() || !model.get()) return {};
        return juce::juceString (model.get()).trim();
    }

    inline const juce::String& deviceModel()
    {
        static const auto model = readModel();
        return model;
    }
   #endif

    inline Quality deviceDefault()
    {
       #if JUCE_ANDROID
        // Stable for the process. Avoid re-probing while a project loads or plays.
        static const auto detected = []
        {
            bool lowRam = false;
           #if defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
            lowRam = juce::apexAndroidLowMemoryGraphicsEnabled();
           #endif
            return androidDefault (juce::SystemStats::getMemorySizeInMegabytes(), lowRam,
                                   deviceModel().equalsIgnoreCase ("SM-P610"));
        }();
        return detected;
       #elif JUCE_IOS
        static const auto totalMiB = juce::SystemStats::getMemorySizeInMegabytes();
        return totalMiB > 0 && totalMiB <= 4096 ? Quality::Lite : Quality::High;
       #else
        return Quality::High;
       #endif
    }

    inline void restoreQuality()
    {
        // The boot view and DAW share a single preference read per launch.
        static bool restored = false;
        if (restored) return;
        restored = true;
        juce::PropertiesFile settings (settingsOptions());
       #if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
        boostEnabled.store (settings.getBoolValue ("audioBoost", false), std::memory_order_relaxed);
       #endif
        const auto saved = settings.getValue ("graphicsQuality").toStdString();
       #if JUCE_ANDROID || JUCE_IOS
        select (preferenceId (saved, true), deviceDefault());
       #else
        select (preferenceId (saved, false), Quality::High);
       #endif
    }

    inline bool applyPreference (int id)
    {
        juce::PropertiesFile settings (settingsOptions());
       #if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
        if (id == boostId)
        {
            boostEnabled.store (!boost(), std::memory_order_relaxed);
            settings.setValue ("audioBoost", boost());
            return settings.saveIfNeeded();
        }
       #endif
        select (id, deviceDefault());
        settings.setValue ("graphicsQuality", juce::String (followsDevice ? "Auto" : name (quality())));
        return settings.saveIfNeeded();
    }
}
