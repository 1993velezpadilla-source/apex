#pragma once
#include "GraphicsQuality.h"
#include <juce_data_structures/juce_data_structures.h>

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

    inline void restoreQuality()
    {
        juce::PropertiesFile settings (settingsOptions());
        setQuality (fromName (settings.getValue ("graphicsQuality").toStdString()));
    }

    inline bool applyQuality (Quality q)
    {
        setQuality (q);
        juce::PropertiesFile settings (settingsOptions());
        settings.setValue ("graphicsQuality", juce::String (name (q)));
        return settings.saveIfNeeded();
    }
}
