#pragma once
#include <JuceHeader.h>
#include <map>
#include <set>
#include "FilePublicationCore.h"
#include "ProjectDocumentIO.h"
#include "StoredZipWriter.h"

namespace DAW
{
// .apex (formerly .apexzip) is a ZIP envelope containing project.dawproj, a versioned manifest,
// and unmodified media. Plugin identities/state stay in the existing project XML.
// All work here is non-realtime, on a document worker after GUI state capture.
struct PortableProjectCore final
{
    static constexpr juce::int64 maxExpandedBytes = 2ll * 1024 * 1024 * 1024 - 16 * 1024 * 1024;
    static constexpr int maxEntries = 20000;

    static juce::String checksum(const juce::File& file)
    {
        auto in=file.createInputStream();
        if (!in) return {};
        juce::uint64 hash=14695981039346656037ull;
        std::array<unsigned char,65536> buffer;
        juce::int64 total=0;
        for (;;)
        {
            const int n=in->read(buffer.data(),(int)buffer.size());
            if (n<0) return {};
            if (n==0) break;
            for (int i=0;i<n;++i) hash=(hash^buffer[(size_t)i])*1099511628211ull;
            total+=n;
        }
        return total==file.getSize() ? juce::String::toHexString((juce::int64)hash) : juce::String();
    }

    static bool portableComponent(const juce::String& value)
    {
        if (value.isEmpty() || value == "." || value == ".." || value.endsWithChar('.')
            || value.endsWithChar(' ') || value.containsAnyOf("<>:\"/\\|?*")) return false;
        for (auto p = value.getCharPointer(); !p.isEmpty(); ++p)
            if (*p < 32) return false;
        const auto stem = value.upToFirstOccurrenceOf(".", false, false).trimEnd().toUpperCase();
        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL"
            || stem == "CONIN$" || stem == "CONOUT$") return false;
        return !(stem.length() == 4 && (stem.startsWith("COM") || stem.startsWith("LPT"))
                 && juce::String::fromUTF8("123456789\xc2\xb9\xc2\xb2\xc2\xb3").containsChar(stem[3]));
    }

    static juce::String portableMediaName(const juce::String& original)
    {
        if (portableComponent(original) && original.getNumBytesAsUTF8() <= 120) return original;
        const auto suffix = original.containsChar('.') ? original.fromLastOccurrenceOf(".", false, false) : juce::String();
        const auto extension = suffix.retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789").substring(0, 12);
        return extension.isEmpty() ? juce::String("Audio") : "Audio." + extension;
    }

    static bool safeName(const juce::String& path)
    {
        if (path.isEmpty() || path.startsWithChar('~') || path.startsWithChar('/') || path.containsChar('\\') || path.containsChar(':')) return false;
        for (const auto& part : juce::StringArray::fromTokens(path, "/", ""))
            if (part.isEmpty() || part == "." || part == "..") return false;
        return true;
    }

    // Map legacy packages made on a filesystem allowing Windows device names
    // or punctuation. Keep manifest keys intact and relocate only disk names.
    static juce::String localEntryName(const juce::String& path)
    {
        if (path == "manifest.xml" || path == "project.dawproj") return path;
        if (!safeName(path)) return {};
        const auto parts = juce::StringArray::fromTokens(path, "/", "");
        if (parts.size() != 3 || parts[0] != "Media" || !parts[1].containsOnly("0123456789")) return {};
        return "Media/" + parts[1] + "/" + portableMediaName(parts[2]);
    }

    static bool pack(juce::ValueTree state, const juce::File& destination, juce::String& error)
    {
        state = state.createCopy();
        if (!state.hasType("DAWProject")) { error = "Invalid project snapshot."; return false; }
        if (!destination.getParentDirectory().createDirectory().wasOk())
        { error = "Could not create export folder."; return false; }
        juce::ValueTree manifest("APEXPackage");
        manifest.setProperty("version", 1, nullptr);
        std::map<juce::String, juce::String> assets;
        juce::int64 total = 0;
        std::function<bool(juce::ValueTree)> collect = [&](juce::ValueTree node)
        {
            if (node.hasType("AudioClip") && node.getProperty("sourceFile").toString().isEmpty())
            {
                error = "An audio clip has no source file. Relink its audio before saving.";
                return false;
            }
            // Includes inactive playlist takes and Vocal Tune source references.
            if (node.hasProperty("sourceFile"))
            {
                const auto path = node.getProperty("sourceFile").toString();
                if (path.isNotEmpty())
                {
                    auto it = assets.find(path);
                    if (it == assets.end())
                    {
                        if (!juce::File::isAbsolutePath(path)) { error = "Unresolved media: " + path; return false; }
                        juce::File file(path);
                        if (file == destination) { error = "Cannot overwrite a project audio source."; return false; }
                        if (!file.existsAsFile() || file.getSize() <= 0) { error = "Missing or empty media: " + path; return false; }
                        total += file.getSize();
                        if (total > maxExpandedBytes || assets.size() >= maxEntries - 2)
                        { error = "Project exceeds the portable package size limit."; return false; }
                        const auto entry = "Media/" + juce::String((int) assets.size()) + "/" + portableMediaName(file.getFileName());
                        it = assets.emplace(path, entry).first;
                        juce::ValueTree asset("Asset");
                        asset.setProperty("path", entry, nullptr);
                        asset.setProperty("size", file.getSize(), nullptr);
                        const auto hash=checksum(file);
                        if (hash.isEmpty()) { error="Could not read media: "+path; return false; }
                        asset.setProperty("checksum",hash,nullptr);
                        manifest.addChild(asset, -1, nullptr);
                    }
                    node.setProperty("sourceFile", it->second, nullptr);
                }
            }
            for (auto child : node) if (!collect(child)) return false;
            return true;
        };
        if (!collect(state)) return false;
        auto relink = state.getChildWithName("MediaRelink");
        if (relink.isValid()) state.removeChild(relink, nullptr);
        auto xml = state.createXml();
        auto meta = manifest.createXml();
        const auto projectText=xml->toString();
        const auto manifestText = meta->toString();
        juce::TemporaryFile temp(destination);
        bool written = false;
        {
            juce::FileOutputStream out(temp.getFile());
            StoredZipWriter zip(out);
            written=out.openedOk();
            for (const auto& asset:assets)
                if (written) written=zip.addFile(juce::File(asset.first),asset.second);
            written=written && zip.addText(projectText,"project.dawproj")
                && zip.addText(manifestText,"manifest.xml") && zip.finish();
            out.flush();
            written = written && out.getStatus().wasOk();
        }
        if (!written) { error = "Could not write the portable project."; return false; }
        // Round-trip the candidate before publication; the temporary workspace
        // also proves that every media reference can be resolved independently.
        auto checkFolder = destination.getParentDirectory().getChildFile(".apex-check-" + juce::Uuid().toString());
        juce::File checked;
        const bool valid = unpack(temp.getFile(), checkFolder, checked, error);
        checkFolder.deleteRecursively();
        return valid && publishFileTransactionally(temp.getFile(), destination, error);
    }

    // An open project, Undo and recovery can all reference extracted audio.
    // Keep verified audio in private storage, reusing identical source bytes on
    // every open. Never replace an existing source or trust a checksum alone.
    static bool openDocument(const juce::File& archive, juce::ValueTree& state, juce::String& error,
                             const juce::File& root = ProjectDocumentIO::storageRoot())
    {
        const auto store = root.getChildFile("PackageMedia");
        if (store.isSymbolicLink() || store.createDirectory().failed())
        { error = "Cannot create the project media folder."; return false; }
        const auto folder = store.getChildFile(".open-" + juce::Uuid().toString());
        juce::File ignored;
        if (!unpack(archive, folder, ignored, error, &state)) return false;
        folder.deleteRecursively();
        return true;
    }

    static bool unpack(const juce::File& archive, const juce::File& folder,
                       juce::File& project, juce::String& error, juce::ValueTree* workingState = nullptr)
    {
        juce::ZipFile zip(archive);
        if (zip.getNumEntries() < 2 || zip.getNumEntries() > maxEntries)
        { error = "Invalid Apex portable project."; return false; }
        std::set<juce::String> names;
        juce::int64 total = 0;
        for (int i = 0; i < zip.getNumEntries(); ++i)
        {
            const auto* entry = zip.getEntry(i);
            if (!entry || !safeName(entry->filename) || entry->isSymbolicLink
                || localEntryName(entry->filename).isEmpty()
                || !names.insert(localEntryName(entry->filename).toLowerCase()).second || entry->uncompressedSize < 0
                || entry->uncompressedSize > maxExpandedBytes - total)
            { error = "The package contains an unsafe or oversized entry."; return false; }
            total += entry->uncompressedSize;
        }
        if (zip.getIndexOfFileName("project.dawproj") < 0 || zip.getIndexOfFileName("manifest.xml") < 0
            || folder.exists() || !folder.createDirectory().wasOk())
        { error = "Package is missing its project/manifest, or extraction folder is unavailable."; return false; }
        auto fail = [&](const juce::String& message) { error = message; folder.deleteRecursively(); return false; };
        for (int i = 0; i < zip.getNumEntries(); ++i)
        {
            const auto* entry = zip.getEntry(i);
            auto in = std::unique_ptr<juce::InputStream>(zip.createStreamForEntry(i));
            auto target = folder.getChildFile(localEntryName(entry->filename));
            if (!in || !target.getParentDirectory().createDirectory().wasOk()) return fail("Could not read a package entry.");
            bool ok=false;
            {
                juce::FileOutputStream out(target);
                // Bound decompression by the declared size, and reject extra bytes.
                ok=out.openedOk() && out.writeFromInputStream(*in, entry->uncompressedSize) == entry->uncompressedSize
                    && in->isExhausted();
                out.flush();
                ok=ok && out.getStatus().wasOk();
            }
            in.reset();
            if (!ok) return fail("Package entry is truncated or could not be extracted.");
        }
        auto meta = juce::XmlDocument::parse(folder.getChildFile("manifest.xml"));
        auto xml = juce::XmlDocument::parse(folder.getChildFile("project.dawproj"));
        if (!meta || !meta->hasTagName("APEXPackage") || meta->getIntAttribute("version") != 1
            || !xml || !xml->hasTagName("DAWProject")) return fail("Unsupported or invalid package manifest/project.");
        auto manifest = juce::ValueTree::fromXml(*meta);
        std::set<juce::String> media;
        for (auto asset : manifest)
        {
            const auto path = asset.getProperty("path").toString();
            if (localEntryName(path).isEmpty() || !path.startsWith("Media/") || !media.insert(path).second
                || folder.getChildFile(localEntryName(path)).getSize() != (juce::int64) asset.getProperty("size")
                || !folder.getChildFile(localEntryName(path)).existsAsFile()
                || asset.getProperty("checksum").toString().isEmpty()
                || checksum(folder.getChildFile(localEntryName(path))) != asset.getProperty("checksum").toString()) return fail("Package media does not match its manifest.");
        }
        std::map<juce::String, juce::File> sources;
        for (auto asset : manifest)
        {
            const auto path = asset.getProperty("path").toString();
            const auto extracted = folder.getChildFile(localEntryName(path));
            if (!workingState) { sources.emplace(path, extracted); continue; }
            // The manifest value has already been checked against actual bytes.
            const auto group = folder.getParentDirectory().getChildFile(asset.getProperty("checksum").toString());
            if (group.isSymbolicLink() || group.createDirectory().failed()) return fail("Could not create project media storage.");
            auto stored = group.getChildFile(extracted.getFileName());
            if (stored.isSymbolicLink()) return fail("Invalid project media path.");
            if (stored.exists())
            {
                auto a = extracted.createInputStream();
                auto b = stored.createInputStream();
                if (a && b && extracted.getSize() == stored.getSize() && ProjectDocumentIO::equal(*a,*b))
                {
                    sources.emplace(path, stored);
                    continue;
                }
                stored = stored.getNonexistentSibling();
            }
            if (!extracted.moveFileTo(stored)) return fail("Could not keep project audio.");
            sources.emplace(path, stored);
        }
        auto state = juce::ValueTree::fromXml(*xml);
        std::function<bool(juce::ValueTree)> resolve = [&](juce::ValueTree node)
        {
            if ((node.hasType("Slot") && node.getParent().hasType("PluginChain"))
                || (node.hasType("ClipFxSlot") && node.getParent().hasType("ClipFxClip")))
                node.setProperty("portableSlot", true, nullptr);
            if (node.hasProperty("sourceFile"))
            {
                const auto path = node.getProperty("sourceFile").toString();
                if (path.isNotEmpty())
                {
                    if (media.count(path) == 0) return false;
                    node.setProperty("sourceFile", sources.at(path).getFullPathName(), nullptr);
                }
            }
            for (auto child : node) if (!resolve(child)) return false;
            return true;
        };
        if (!resolve(state)) return fail("Package contains a media reference outside its manifest.");
        if (workingState) { *workingState = std::move(state); return true; }
        project = folder.getChildFile(archive.getFileNameWithoutExtension() + ".dawproj");
        if (!state.createXml()->writeTo(project)) return fail("Could not prepare extracted project.");
        return true;
    }
};
}
