#pragma once
#include <juce_core/juce_core.h>
#include <algorithm>
#include <set>
#include <vector>

namespace DAW
{
// Disk access is confined to the document worker. Only the snapshot crosses
// into the UI. Files/iCloud access stays with the platform document picker.
struct ProjectCatalog
{
    struct Item
    {
        juce::File file;
        juce::String key, title, location;
        juce::Time modified;
        juce::int64 size = 0;
    };

    std::vector<Item> items;
    std::set<juce::String> favourites;
    bool favouritesReadable = true;

    static ProjectCatalog read(const juce::File& root, const juce::File& settings,
                               const std::vector<juce::File>& recent)
    {
        ProjectCatalog result;
        if (settings.exists())
        {
            const auto data = juce::JSON::parse(settings);
            if (const auto* array = data.getArray())
            {
                for (const auto& entry : *array)
                    if (entry.isString()) result.favourites.insert(entry.toString());
                    else result.favouritesReadable = false;
            }
            else result.favouritesReadable = false; // Never overwrite unreadable settings.
        }

        std::set<juce::File> seen;
        const auto add = [&](const juce::File& file)
        {
            const bool package = file.hasFileExtension("apex;apexzip;zip");
            if ((!package && !file.hasFileExtension("dawproj")) || file.isSymbolicLink()
                || !file.existsAsFile() || file.isHidden() || file.getSize() <= 0
                || !seen.insert(file).second) return;
            const auto dir = file.getParentDirectory();
            const bool local = file.isAChildOf(root);
            if (package)
            {
                // Autosaves can also end in .apex. Never list an internal XML
                // snapshot or a random ZIP as a user project.
                auto input = file.createInputStream();
                if (!input || input->readByte() != 'P' || input->readByte() != 'K') return;
                const juce::ZipFile zip(file);
                if (zip.getIndexOfFileName("project.dawproj") < 0 || zip.getIndexOfFileName("manifest.xml") < 0) return;
            }
            else if (local)
            {
                // Failed provider imports may leave an unrelated file behind.
                // A bounded header check is enough for discovery. Open still
                // goes through ProjectManager's full parse and restore gates.
                const auto header = juce::XmlDocument(file).getDocumentElement(true);
                if (!header || !header->hasTagName("DAWProject")) return;
            }
            // iOS may assign a new sandbox prefix between launches. Keep the
            // identity of private working copies relative to APEX/Projects.
            const auto id = local ? "apex/" + file.getRelativePathFrom(root) : file.getFullPathName();
            const auto location = local ? "Local copy " + dir.getFileName().substring(0, 8)
                                        : dir.getFileName();
            result.items.push_back({file, id, file.getFileNameWithoutExtension(), location,
                                    file.getLastModificationTime(), file.getSize()});
        };
        // Only the top level of each imported document. Do not recurse into
        // unpacked Media, backups, autosaves or arbitrary user directories.
        using File = juce::File;
        if (root.isDirectory() && !root.isSymbolicLink())
            for (const auto& folder : juce::RangedDirectoryIterator(root, false, "*",
                     File::findDirectories | File::ignoreHiddenFiles, File::FollowSymlinks::no))
            {
                const auto& dir = folder.getFile();
                if (dir.isSymbolicLink()) continue;
                // PortableProjectCore keeps the ZIP's raw project.dawproj
                // beside a relinked document named for the archive. Only the
                // latter is editable. They coincide for project.apexzip.
                const bool unpacked = dir.getFileName().endsWith("-unpacked");
                const auto embedded = dir.getChildFile("project.dawproj");
                const auto before = result.items.size();
                for (const auto& child : juce::RangedDirectoryIterator(dir, false, "*",
                         File::findFiles | File::ignoreHiddenFiles, File::FollowSymlinks::no))
                    if (!unpacked || child.getFile() != embedded) add(child.getFile());
                if (unpacked && before == result.items.size()) add(embedded);
            }
        for (const auto& file : recent) add(file);
       #if !JUCE_ANDROID && !JUCE_IOS
        // Desktop users can pin documents beyond the ten-item recent list.
        for (const auto& key : result.favourites)
            if (File::isAbsolutePath(key)) add(File(key));
       #endif
        return result;
    }

    static bool writeFavourites(const juce::File& settings, const std::set<juce::String>& keys)
    {
        juce::Array<juce::var> values;
        for (const auto& key : keys) values.add(key);
        return settings.getParentDirectory().createDirectory().wasOk()
            && settings.replaceWithText(juce::JSON::toString(juce::var(values)));
    }

    // Return snapshot indices. Never use a displayed row as a file identity.
    std::vector<size_t> rows(juce::String query, bool byName, bool favouritesOnly) const
    {
        std::vector<size_t> visible;
        query = query.trim();
        for (size_t i = 0; i < items.size(); ++i)
        {
            const auto& entry = items[i];
            if (favouritesOnly && !favourites.count(entry.key)) continue;
            if (query.isNotEmpty() && !entry.title.containsIgnoreCase(query)
                && !entry.location.containsIgnoreCase(query)) continue;
            visible.push_back(i);
        }
        std::sort(visible.begin(), visible.end(), [&](size_t a, size_t b)
        {
            const auto& x = items[a];
            const auto& y = items[b];
            if (!byName && x.modified != y.modified) return x.modified > y.modified;
            const auto order = x.title.compareNatural(y.title);
            return order != 0 ? order < 0 : x.key < y.key;
        });
        return visible;
    }
};
}
