#pragma once
#include <JuceHeader.h>
#include <array>
#include <optional>
#include "FilePublicationCore.h"
#if JUCE_ANDROID
 #include "AndroidSharedDocument.h"
#endif

namespace DAW
{
#if JUCE_IOS
namespace ios
{
    juce::String encodeProjectBookmark(juce::URL url);
    bool restoreProjectBookmark(juce::URL& url, const juce::String& base64);
}
#endif

// The URL is retained by value: iOS security bookmarks live inside it.
// Android document-provider URLs must never be converted to filesystem paths.
struct ProjectDocumentIO final
{
    enum class SaveTarget { chooseLocation, existingLocal, existingProvider };
    static constexpr SaveTarget targetForSave(bool hasFile, bool hasProvider, bool needsMigration, bool recovered)
    {
        if (!hasFile || needsMigration || recovered) return SaveTarget::chooseLocation;
        return hasProvider ? SaveTarget::existingProvider : SaveTarget::existingLocal;
    }

    // Origin records are stored in a private catalog outside the project
    // and archive. A transferred project cannot grant access to a file.
    static juce::File storageRoot()
    {
        return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("APEX");
    }

    static juce::File originRecord(const juce::File& local, const juce::File& apex = storageRoot())
    {
        const auto projects = apex.getChildFile("Projects");
        const auto parent = local.getParentDirectory();
        if (parent.getParentDirectory() != projects || !local.hasFileExtension("dawproj;apex;apexzip;zip")) return {};
        return apex.getChildFile("DocumentOrigins").getChildFile(parent.getFileName() + ".xml");
    }

    static void rememberOrigin(const juce::File& local, const juce::URL& url, const juce::File& apex = storageRoot())
    {
        const auto record = originRecord(local, apex);
        if (record == juce::File() || (!url.isLocalFile() && url.getScheme() != "content")) return;
        juce::XmlElement xml("APEX_DOCUMENT_ORIGIN");
        xml.setAttribute("project", local.getFileName());
        xml.setAttribute("url", url.toString(true));
       #if JUCE_ANDROID
        if (url.getScheme() == "content")
            juce::AndroidDocumentPermission::takePersistentReadWriteAccess(url);
       #elif JUCE_IOS
        xml.setAttribute("bookmark", ios::encodeProjectBookmark(url));
       #endif
        if (!record.getParentDirectory().createDirectory().wasOk() || !xml.writeTo(record))
            juce::Logger::writeToLog("[PROJECT] Could not remember the external document origin");
    }

    static std::optional<juce::URL> recallOrigin(const juce::File& local, const juce::File& apex = storageRoot())
    {
        const auto record = originRecord(local, apex);
        if (record == juce::File() || !record.existsAsFile() || record.getSize() > 1024 * 1024) return {};
        const auto xml = juce::XmlDocument::parse(record);
        if (!xml || !xml->hasTagName("APEX_DOCUMENT_ORIGIN") || xml->getStringAttribute("project") != local.getFileName()) return {};
        juce::URL url(xml->getStringAttribute("url"));
        if (url.isEmpty() || (!url.isLocalFile() && url.getScheme() != "content")) return {};
       #if JUCE_IOS
        const auto bookmark = xml->getStringAttribute("bookmark");
        if (bookmark.isNotEmpty() && !ios::restoreProjectBookmark(url, bookmark)) return {};
       #endif
        // Keep the original target even when a provider later revokes
        // permission. Publication then reports failure instead of silently
        // creating another provider document or overwriting another file.
        return url;
    }

    // On the document worker only. Reopening the same provider document
    // should reuse its existing Projects entry, including its favourites.
    // A different provider, or a version changed elsewhere, must not replace
    // the last good local copy simply because the display name matches.
    static juce::File matchingWorkingCopy(const juce::File& imported, const juce::URL& url,
                                           const juce::File& apex = storageRoot())
    {
        const auto origins = apex.getChildFile("DocumentOrigins");
        if (!origins.isDirectory() || origins.isSymbolicLink() || !imported.existsAsFile()) return {};
        const auto size = imported.getSize();
        for (const auto& entry : juce::RangedDirectoryIterator(origins, false, "*.xml",
                juce::File::findFiles | juce::File::ignoreHiddenFiles, juce::File::FollowSymlinks::no))
        {
            const auto& record = entry.getFile();
            const auto key = record.getFileNameWithoutExtension();
            if (record.isSymbolicLink() || key.length() != 32 || !key.containsOnly("0123456789abcdefABCDEF")) continue;
            const auto folder = apex.getChildFile("Projects").getChildFile(key);
            const auto candidate = folder.getChildFile(imported.getFileName());
            if (candidate == imported || folder.isSymbolicLink() || candidate.isSymbolicLink()
                || !candidate.existsAsFile() || candidate.getSize() != size) continue;
            const auto known = recallOrigin(candidate, apex);
            if (!known || known->toString(true) != url.toString(true)) continue;
            auto previous = candidate.createInputStream();
            auto selected = imported.createInputStream();
            if (previous && selected && equal(*previous, *selected)) return candidate;
        }
        return {};
    }

    static std::unique_ptr<juce::InputStream> read(const juce::URL& url)
    {
       #if JUCE_ANDROID
        if (url.getScheme() == "content")
        {
            const auto doc = juce::AndroidDocument::fromDocument(url);
            return doc ? doc.createInputStream() : AndroidSharedDocument::open(url);
        }
       #endif
        auto input = url.createInputStream(juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress));
        if (const auto* file = dynamic_cast<const juce::FileInputStream*>(input.get()))
            if (!file->openedOk()) return nullptr;
        return input;
    }

    static juce::String name(const juce::URL& url)
    {
       #if JUCE_ANDROID
        if (url.getScheme() == "content")
        {
            const auto doc = juce::AndroidDocument::fromDocument(url);
            if (doc) return juce::File::createLegalFileName(doc.getInfo().getName());
        }
       #else
        if (url.isLocalFile()) return juce::File::createLegalFileName(url.getLocalFile().getFileName());
       #endif
        return juce::File::createLegalFileName(url.getFileName());
    }

    static bool copy(juce::InputStream& in, juce::OutputStream& out, bool allowEmpty = false)
    {
        const auto length = in.getTotalLength();
        juce::int64 total = 0;
        std::array<char, 65536> buffer;
        for (;;)
        {
            const int count = in.read(buffer.data(), (int) buffer.size());
            if (count < 0) return false;
            if (count == 0) break;
            if (!out.write(buffer.data(), (size_t) count)) return false;
            total += count;
        }
        out.flush();
        return (allowEmpty || total > 0) && (length <= 0 || total == length);
    }

    static bool equal(juce::InputStream& a, juce::InputStream& b)
    {
        std::array<char, 65536> x, y;
        const auto expected = a.getTotalLength();
        juce::int64 total = 0;
        for (;;)
        {
            const int n = a.read(x.data(), (int) x.size());
            if (n < 0) return false;
            int got = 0;
            while (got < n)
            {
                const int count = b.read(y.data() + got, n - got);
                if (count <= 0) return false;
                got += count;
            }
            if (!std::equal(x.begin(), x.begin() + n, y.begin())) return false;
            total += n;
            if (n == 0) return (expected <= 0 || total == expected) && b.read(y.data(), 1) == 0;
        }
    }

    static bool importDocument(const juce::URL& url, const juce::File& target, juce::String& error)
    {
        auto in = read(url);
        if (!in) { error = "The selected document could not be opened."; return false; }
        if (!target.getParentDirectory().createDirectory().wasOk())
        { error = "Could not create the project folder."; return false; }
        juce::TemporaryFile temp(target);
        bool ok = false;
        {
            juce::FileOutputStream out(temp.getFile());
            ok = out.openedOk() && copy(*in, out) && out.getStatus().wasOk();
        }
        if (!ok) { error = "The selected document is empty or could not be read completely."; return false; }
        return publishFileTransactionally(temp.getFile(), target, error);
    }

    static bool publish(const juce::File& source, const juce::URL& url, juce::String& error)
    {
        // Providers do not offer atomic rename. Preserve a private rollback copy
        // before touching an existing document; verify the bytes by reopening it.
        const auto backupFolder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("APEX/DocumentBackups");
        if (!backupFolder.createDirectory().wasOk())
        { error = "Could not create a document backup. Save was cancelled."; return false; }
        struct Backup
        {
            juce::File file;
            bool retain = false;
            ~Backup() { if (!retain) file.deleteFile(); }
        } backup { backupFolder.getChildFile(juce::Uuid().toString() + ".provider-backup") };
        bool hadPrevious = false;
        if (auto previous = read(url))
        {
            // A provider may report zero/unknown length for nonempty data.
            // Read the stream before deciding whether a previous version exists.
            juce::FileOutputStream saved(backup.file);
            if (!saved.openedOk() || !copy(*previous, saved, true) || saved.getStatus().failed())
            { error = "Could not preserve the previous document. Save was cancelled."; return false; }
            hadPrevious = saved.getPosition() > 0;
        }
        else
       #if !(JUCE_ANDROID || JUCE_IOS)
        if (url.getLocalFile().existsAsFile())
       #endif
        {
            error = "The provider did not allow a backup of the selected document. Save was cancelled.";
            return false;
        }
        if (writeAndVerify(source, url)) return true;
        const bool restored = !hadPrevious || writeAndVerify(backup.file, url);
        error = restored ? "The document could not be saved completely. The local project copy is retained."
                         : "The provider rejected save and rollback. The local project copy is retained.";
        if (!restored)
        {
            // Keep the pre-write copy independently of the export worker's
            // temporary workspace, which is removed after completion.
            backup.retain = true;
            error += " Previous document backup: " + backup.file.getFullPathName();
        }
        return false;
    }

private:
    static bool writeAndVerify(const juce::File& source, const juce::URL& url)
    {
        auto in = source.createInputStream();
        if (!in || source.getSize() <= 0) return false;
        std::unique_ptr<juce::OutputStream> out;
       #if JUCE_ANDROID
        if (url.getScheme() == "content")
        {
            const auto doc = juce::AndroidDocument::fromDocument(url);
            if (!doc) return false;
            out = doc.createOutputStream();
        }
        else if (url.isLocalFile())
            out = url.getLocalFile().createOutputStream();
       #else
        out = url.createOutputStream();
       #endif
        if (!out) return false;
        // FileOutputStream opens at EOF. iOS bookmark wrappers derive from it.
        if (auto* local = dynamic_cast<juce::FileOutputStream*>(out.get()))
            if (!local->setPosition(0) || local->truncate().failed()) return false;
        if (!copy(*in, *out)) return false;
        out.reset(); // Close the provider descriptor before reopening.
        in = source.createInputStream();
        auto check = read(url);
        return in && check && equal(*in, *check);
    }
};
}
