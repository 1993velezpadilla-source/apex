#pragma once
#include "PortableProjectCore.h"

namespace DAW
{
// Document worker only. A provider document and its private mirror must be
// produced from the exact same frozen snapshot, even on a very slow provider.
struct ProjectPackageWriter final
{
    static juce::String projectName(juce::String base)
    {
        base = juce::File::createLegalFileName(base).trim();
        if (base.endsWithIgnoreCase(".apex")) base = base.dropLastCharacters(5);
        while (base.getNumBytesAsUTF8() > 200) base = base.dropLastCharacters(1);
        base = base.trimCharactersAtEnd(" .");
        return (base.isEmpty() ? juce::String("Untitled") : base) + ".apex";
    }

   #if JUCE_ANDROID
    // ACTION_CREATE_DOCUMENT may drop the suggested suffix if the user
    // retypes the entire title. Only rename a fresh, empty picker document.
    // A rename can issue a completely different provider URI.
    static bool ensureNewProjectName(juce::URL& provider, juce::String& name, juce::String& error)
    {
        if (name.endsWithIgnoreCase(".apex")) return true;
        auto doc = juce::AndroidDocument::fromDocument(provider);
        if (doc && name.isNotEmpty() && doc.getInfo().canRename() && doc.getInfo().getSizeInBytes() == 0)
        {
            bool empty = false;
            if (auto stream = doc.createInputStream())
            {
                char first = 0;
                empty = stream->read(&first, 1) == 0;
            }
            if (empty && doc.renameTo(projectName(name)))
            {
                provider = doc.getUrl();
                name = ProjectDocumentIO::name(provider);
                if (name.endsWithIgnoreCase(".apex")) return true;
            }
        }
        error = "This location did not keep the .apex extension. Choose a project name ending in .apex.";
        return false;
    }
   #endif

    // Keep the existing optional local history, after the new package has
    // passed its round-trip. Full audio packages are larger than XML, so
    // cap each project at 20 revisions or 512 MiB, retaining at least one
    // previous revision when free space allows.
    static void keepPrevious(const juce::File& previous)
    {
        if (!previous.existsAsFile() || previous.getSize() <= 0 || previous.isSymbolicLink()) return;
        const auto parent = previous.getParentDirectory().getChildFile(".backups");
        const auto dir = parent.getChildFile(previous.getFileNameWithoutExtension() + ".history");
        if (parent.isSymbolicLink() || dir.isSymbolicLink() || dir.createDirectory().failed()) return;
        if (dir.getBytesFreeOnVolume() < previous.getSize() + 32 * 1024 * 1024) return;
        const auto stamp = juce::Time::getCurrentTime().formatted("%Y%m%d_%H%M%S") + "_"
            + juce::String(juce::Time::currentTimeMillis()) + "_";
        const auto saved = dir.getChildFile("APEX_" + stamp + juce::Uuid().toString() + ".apex");
        juce::String reason;
        if (!FilePublicationCore::copyHistoricalFile(previous, saved, reason)) return;
        auto files = dir.findChildFiles(juce::File::findFiles, false, "APEX_*.apex");
        files.sort();
        juce::int64 bytes = saved.getSize();
        int count = 1;
        for (int i = files.size(); --i >= 0;)
        {
            const auto& revision = files.getReference(i);
            const auto id = revision.getFileNameWithoutExtension().fromLastOccurrenceOf("_", false, false);
            if (revision == saved || revision.isSymbolicLink() || id.length() != 32
                || !id.containsOnly("0123456789abcdefABCDEF")) continue;
            bytes += revision.getSize();
            if (++count > 20 || bytes > 512ll * 1024 * 1024)
                FilePublicationCore::deleteHistoricalFile(revision, reason);
        }
    }

    static bool write(const juce::ValueTree& state, const juce::File& local,
                      const juce::URL& provider, const juce::File& exported, juce::String& error)
    {
        error.clear();
        if (!local.hasFileExtension("apex") || local.getParentDirectory().createDirectory().failed())
        { error = "Could not create the APEX project in the selected folder."; return false; }
        if (provider.isEmpty() && !local.existsAsFile())
            return PortableProjectCore::pack(state, local, error);
        juce::TemporaryFile candidate(local, juce::TemporaryFile::useHiddenFile);
        const auto file = candidate.getFile();
        if (exported != juce::File())
        {
            // iOS Files exports the prepared package in its own picker. Do
            // not rewrite it or request a second grant after the user saved.
            auto selected = ProjectDocumentIO::read(provider);
            auto staged = exported.createInputStream();
            if (!selected || !staged || !ProjectDocumentIO::equal(*selected, *staged))
            { error = "The project exported by Files could not be verified."; return false; }
            if (!exported.copyFileTo(file) || !file.hasIdenticalContentTo(exported))
            { error = "Files saved the project but the local copy could not be verified."; return false; }
        }
        else
        {
            if (!PortableProjectCore::pack(state, file, error)) return false;
            if (!provider.isEmpty() && !ProjectDocumentIO::publish(file, provider, error)) return false;
        }
        keepPrevious(local);
        if (provider.isEmpty()) return publishFileTransactionally(file, local, error);
        if (publishFileTransactionally(file, local, error)) return true;
        error = "The selected document was saved but its private copy could not be updated. " + error;
        return false;
    }
};
}
