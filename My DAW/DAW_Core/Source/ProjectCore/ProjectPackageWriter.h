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

    static bool write(const juce::ValueTree& state, const juce::File& local,
                      const juce::URL& provider, const juce::File& exported, juce::String& error)
    {
        error.clear();
        if (!local.hasFileExtension("apex") || local.getParentDirectory().createDirectory().failed())
        { error = "Could not create the APEX project in the selected folder."; return false; }
        if (provider.isEmpty())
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
            if (!ProjectDocumentIO::publish(file, provider, error)) return false;
        }
        if (publishFileTransactionally(file, local, error)) return true;
        error = "The selected document was saved but its private copy could not be updated. " + error;
        return false;
    }
};
}
