#include "../../Source/ProjectCore/ProjectCatalog.h"
#include <iostream>

#define CHECK(expr) do { if (!(expr)) { std::cerr << "line " << __LINE__ << ": " #expr "\n"; return 1; } } while (false)

int main()
{
    using namespace juce;
    using DAW::ProjectCatalog;
    TemporaryFile temp;
    const auto root = temp.getFile().getChildFile("APEX/Projects");
    const auto settings = temp.getFile().getChildFile("APEX/project-favourites.json");
    const auto a = root.getChildFile("session1/Take 2.dawproj");
    const auto b = root.getChildFile("session2/Take 2.dawproj");
    const auto c = root.getChildFile("session2/Take 10.DAWPROJ");
    const auto d = temp.getFile().getChildFile("elsewhere/Song.dawproj");
    const auto empty = c.getSiblingFile("Empty.dawproj");
    const auto missing = d.getSiblingFile("missing.dawproj");
    for (const auto& f : {a, b, c, d, empty, c.getSiblingFile("Backup/Project.dawproj"),
                          c.getSiblingFile("project.autosave.latest.apex"), c.getSiblingFile("x.wav")})
    {
        CHECK(f.getParentDirectory().createDirectory().wasOk());
        CHECK(f.replaceWithText(f == empty ? "" : "<DAWProject/>"));
    }
    CHECK(c.getSiblingFile("not-project.dawproj").replaceWithText("<NotAProject/>"));
    const auto raw = root.getChildFile("abc-unpacked/project.dawproj");
    const auto standalone = root.getChildFile("xyz-unpacked/project.dawproj");
    CHECK(raw.getParentDirectory().createDirectory().wasOk());
    CHECK(standalone.getParentDirectory().createDirectory().wasOk());
    CHECK(raw.replaceWithText("<DAWProject/>"));
    CHECK(standalone.replaceWithText("<DAWProject/>"));
    CHECK(raw.getSiblingFile("Unpacked Mix.dawproj").replaceWithText("<DAWProject/>"));
    CHECK(a.setLastModificationTime(Time::getCurrentTime() - RelativeTime::days(1)));
    CHECK(c.setLastModificationTime(Time::getCurrentTime() + RelativeTime::days(1)));
    const auto catalog = ProjectCatalog::read(root, settings, {a, a, b, missing, d});
    CHECK(catalog.items.size() == 6);
    CHECK(catalog.rows("project", true, false).size() == 1);
    CHECK(catalog.rows("Unpacked Mix", true, false).size() == 1);
    CHECK(catalog.favouritesReadable && catalog.favourites.empty());
    CHECK(catalog.items[catalog.rows({}, false, false).front()].file == c);
    CHECK(catalog.items[catalog.rows({}, false, false).back()].file == a);
    const auto sorted = catalog.rows("  tAKe  ", true, false);
    CHECK(sorted.size() == 3 && catalog.items[sorted.back()].file == c);
    CHECK(catalog.rows("session2", true, false).size() == 2);
    CHECK(catalog.rows("unknown", false, false).empty());
    const auto chosen = catalog.items[catalog.rows("session1", false, false).front()];
    CHECK(chosen.file == a);
    CHECK(ProjectCatalog::writeFavourites(settings, {chosen.key}));
    const auto moved = root.getSiblingFile("Relocated");
    CHECK(root.moveFileTo(moved));
    auto second = ProjectCatalog::read(moved, settings, {});
    auto favourites = second.rows({}, true, true);
    CHECK(favourites.size() == 1);
    CHECK(second.items[favourites.front()].file == moved.getChildFile("session1/Take 2.dawproj"));
    CHECK(ProjectCatalog::writeFavourites(settings, {}));
    CHECK(ProjectCatalog::read(moved, settings, {}).rows({}, true, true).empty());
    CHECK(settings.replaceWithText("invalid"));
    CHECK(!ProjectCatalog::read(moved, settings, {}).favouritesReadable);
    CHECK(settings.loadFileAsString() == "invalid");
    CHECK(d.loadFileAsString() == "<DAWProject/>");
    std::cout << "APEX_PROJECT_CATALOG_PASS\n";
}
