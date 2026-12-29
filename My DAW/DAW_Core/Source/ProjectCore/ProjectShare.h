#pragma once
#include "ProjectPackageWriter.h"
#if JUCE_ANDROID
 #include "../DeviceCore/AndroidJni.h"
#endif

namespace DAW::ProjectShare
{
// All shares are snapshots. Never grant access to the working project, a
// writable save destination, or an earlier version sharing the same filename.
inline juce::File cache()
{
   #if JUCE_ANDROID
    // The only cache-path exposed through ApexProjectProvider.
    auto folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("cache");
   #elif JUCE_LINUX
    auto folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("APEX");
   #else
    auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory);
   #endif
    return folder.getChildFile("APEX-ProjectShares");
}

inline bool isSnapshotId(const juce::String& name)
{
    return name.length() == 32 && name.containsOnly("0123456789abcdefABCDEF");
}

inline bool isSnapshotDirectory(const juce::File& folder)
{
    return isSnapshotId(folder.getFileName())
        && folder.getParentDirectory() == cache() && !folder.isSymbolicLink()
        && !folder.getParentDirectory().isSymbolicLink();
}

inline void discard(const juce::File& package)
{
    const auto folder = package.getParentDirectory();
    if (!package.hasFileExtension("apex") || !isSnapshotDirectory(folder)) return;
    if (!package.isSymbolicLink() && package.existsAsFile()) package.deleteFile();
    folder.deleteFile(); // only if empty
}

// A recipient can open a file long after the chooser has closed, even
// after APEX restarts. Expire old snapshots off the message/audio threads.
inline void removeExpired()
{
    const auto root = cache();
    if (!root.isDirectory() || root.isSymbolicLink()) return;
    const auto cutoff = juce::Time::getCurrentTime() - juce::RelativeTime::days(1);
    for (const auto& entry : juce::RangedDirectoryIterator(root, false, "*",
             juce::File::findDirectories, juce::File::FollowSymlinks::no))
    {
        const auto folder = entry.getFile();
        if (!isSnapshotDirectory(folder) || folder.getLastModificationTime() >= cutoff) continue;
        for (const auto& item : juce::RangedDirectoryIterator(folder, false, "*.apex",
                 juce::File::findFiles, juce::File::FollowSymlinks::no))
            if (!item.getFile().isSymbolicLink() && item.getFile().getLastModificationTime() < cutoff)
                item.getFile().deleteFile();
        // A force quit during package verification can leave extracted
        // audio in the writer's scratch directory. Preserve unrelated files.
        for (const auto& item : juce::RangedDirectoryIterator(folder, false, ".apex-check-*",
                 juce::File::findDirectories, juce::File::FollowSymlinks::no))
        {
            const auto work = item.getFile();
            if (isSnapshotId(work.getFileName().fromFirstOccurrenceOf(".apex-check-", false, false))
                && !work.isSymbolicLink() && work.getLastModificationTime() < cutoff)
                work.deleteRecursively(false);
        }
        folder.deleteFile();
    }
}

inline juce::File temporaryFile(const juce::String& baseName)
{
    removeExpired();
    const auto folder = cache().getChildFile(juce::Uuid().toString());
    if (!isSnapshotDirectory(folder) || folder.exists() || folder.createDirectory().failed()) return {};
    return folder.getChildFile(ProjectPackageWriter::projectName(baseName));
}

#if JUCE_WINDOWS || JUCE_MAC
bool showNative(juce::Component&, const juce::File&);
void shutdown();
#elif JUCE_IOS
inline std::shared_ptr<juce::ScopedMessageBox> activeSheet;
inline void shutdown() { activeSheet.reset(); }
#elif JUCE_ANDROID
inline bool showNative(juce::Component&, const juce::File& package)
{
    auto* env = juce::getEnv();
    const auto activity = juce::getMainActivity();
    if (!activity) return false;
    const juce::LocalRef<jclass> type(env->GetObjectClass(activity.get()));
    const auto share = env->GetMethodID(type.get(), "apexShareProject", "(Ljava/lang/String;)Z");
    const auto opened = share && env->CallBooleanMethod(activity.get(), share,
        juce::javaString(package.getFullPathName()).get());
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    return opened;
}

inline juce::URL takeLaunchDocument()
{
    auto* env = juce::getEnv();
    const auto activity = juce::getMainActivity();
    if (!activity) return {};
    const juce::LocalRef<jclass> type(env->GetObjectClass(activity.get()));
    const auto take = env->GetMethodID(type.get(), "apexTakeProjectUri", "()Ljava/lang/String;");
    const juce::LocalRef<jstring> uri(take ? static_cast<jstring>(
        env->CallObjectMethod(activity.get(), take)) : nullptr);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return {}; }
    return uri ? juce::URL(juce::juceString(env, uri.get())) : juce::URL();
}

inline void shutdown() {}
#else
inline bool showNative(juce::Component&, const juce::File&) { return false; }
inline void shutdown() {}
#endif

// Message thread. onUnavailable opens Save a Copy without rebinding Save.
// Dismissing a functioning chooser is a cancellation, not a request to save.
inline void show(juce::Component& parent, const juce::File& package, std::function<void()> onUnavailable)
{
    if (isSnapshotDirectory(package.getParentDirectory()) && package.existsAsFile()
        && package.hasFileExtension("apex") && !package.isSymbolicLink())
    {
       #if JUCE_IOS
        activeSheet = std::make_shared<juce::ScopedMessageBox>();
        *activeSheet = juce::ContentSharer::shareFilesScoped({juce::URL(package)},
            [safe = juce::Component::SafePointer<juce::Component>(&parent), package, onUnavailable,
             sheet = std::weak_ptr<juce::ScopedMessageBox>(activeSheet)]
            (bool ok, const juce::String& error)
            {
                if (!ok) discard(package);
                juce::MessageManager::callAsync([safe, sheet, onUnavailable, failed = !ok && error.isNotEmpty()]
                {
                    if (const auto current = sheet.lock(); current && current == activeSheet)
                    {
                        activeSheet.reset();
                        if (safe && failed && onUnavailable) onUnavailable();
                    }
                });
            }, &parent);
        return;
       #else
        if (showNative(parent, package)) return;
       #endif
    }
    discard(package);
    if (onUnavailable) onUnavailable();
}
}
