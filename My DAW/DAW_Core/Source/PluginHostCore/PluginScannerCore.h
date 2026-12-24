#pragma once
#include <JuceHeader.h>
#include "../GenesisCore/GenesisProcessor.h"
#include "../VocalTuneCore/ApexTuneProcessor.h"
#include "../EssentialFX/ApexEssentialProcessors.h"
#include "../PluginScanCore/IOSAudioUnitCatalog.h"
#include "../PluginScanCore/PluginBrowserFeedCore.h"
#include "../PluginScanCore/PluginScanAuditLogCore.h"
#include "../PluginScanCore/PluginScanDeadmanCore.h"
#include "../PluginScanCore/PluginScanFailureStoreCore.h"
#include "../PluginScanCore/PluginScanFormatsCore.h"
#include "../PluginScanCore/PluginScanHostCoordinatorCore.h"
#include "../PluginScanCore/PluginScanPathsCore.h"
#include "../PluginStorageCore/PluginCacheCore.h"
#include "../G10Core/G10NativePluginFormat.h"
#include "../C4Core/C4NativePluginFormat.h"
#include "../ParametricEQCore/ParametricEQNativePluginFormat.h"
#include "../CompressorCore/ApexOptoLevelerProcessor.h"
#include "../CompressorCore/ApexPrecisionCompressorProcessor.h"
#include "../LimiterCore/ApexLimiterProcessor.h"
#include "../DelayCore/ApexBubblegumDelayProcessor.h"
#include "../ReverieCore/ApexReverieProcessor.h"
#include "../GateCore/ApexPrecisionGateProcessor.h"
#include "../PreampCore/ApexPreampProcessor.h"

namespace DAW {

/**
 * PluginScannerCore
 *
 * Nucleus: single public façade for the rebuilt modular plugin scan system.
 */
class PluginScannerCore
{
public:
    explicit PluginScannerCore(APEX::AutoKey::Send send = {}, APEX::AutoKey::ApplyTempo tempo = {}, APEX::AutoKey::ApplyKey key = {}, APEX::AutoKey::TrackSetup tracks = {})
        : formats_(std::move(send),std::move(tempo),std::move(key),std::move(tracks)), coordinator_(paths_, formats_, cache_, failureStore_, browserFeed_, knownPlugins_)
    {
        auto cacheFile = PluginCacheCore::getDefaultFile();
        auto failureFile = PluginScanFailureStoreCore::getDefaultFile();

        cacheFile.getParentDirectory().createDirectory();

        cache_.loadFromFile(cacheFile);
        failureStore_.loadFromFile(failureFile);
        seedNativeG10Entry();
        hideUnfinishedC4FromBrowser();
        seedNativeParametricEQEntry();
        seedNativeOpto2AEntry();
        seedNativePrecisionC3Entry();
        seedNativeBubblegumLimiterEntry();
        seedNativeBubblegumDelayEntry();
        seedNativeReverieEntry();
        seedNativePrecisionGateEntry();
        seedNativeTuneLiveEntry();
        seedNativePreampEntry();
        seedNativeDeEsserEntry();
        seedEssentialFXEntries();
        cache_.cacheFromDescription(APEX::AutoKey::description());
        for(const auto& design:APEX::Restoration::designs)
            cache_.cacheFromDescription(APEX::Restoration::description(design));
        cache_.cacheFromDescription(APEX::Genesis::description());
        cache_.cacheFromDescription(apex::vocaltune::ApexTuneProcessor::description());
        browserFeed_.rebuildFromCache(cache_, knownPlugins_);

       #if JUCE_IOS && JUCE_PLUGINHOST_AU
        iosWatch_ = ios::observeAudioUnitRegistrations([this] { refreshIOSAudioUnits(); });
       #endif

        PluginScanAuditLogCore::appendStartupTrace(
            "PluginScannerCore::PluginScannerCore",
            "constructor-load",
            cache_.getCount(),
            failureStore_.getCount(),
            "cacheFile=\"" + cacheFile.getFullPathName()
                + "\" failureFile=\"" + failureFile.getFullPathName() + "\"");

        PluginScanAuditLogCore::appendStartupTrace(
            "PluginScannerCore::PluginScannerCore",
            "constructor-preload-known",
            cache_.getCount(),
            failureStore_.getCount(),
            "knownPlugins=" + juce::String(knownPlugins_.getNumTypes()));
        PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "PluginScannerCore::PluginScannerCore"
                " cacheCount=" + juce::String(cache_.getCount())
                + " failureCount=" + juce::String(failureStore_.getCount())
                + " knownPluginCount=" + juce::String(knownPlugins_.getNumTypes()));
        DBG("PluginScannerCore: loaded " + juce::String(cache_.getCount()) + " cached, "
            + juce::String(failureStore_.getCount()) + " failed entries");
    }

    ~PluginScannerCore()
    {
        savePersistentData();
    }

    // ── Search paths ─────────────────────────────────────────────────────

    void addDefaultSearchPaths()
    {
        paths_.buildDefaultPaths(formats_);
        DBG("PluginScannerCore: search paths = " + paths_.toDisplayString());
    }

    void addSearchPath(const juce::File& dir)
    {
        paths_.addSearchPath(dir);
    }

    // ── Scanning ─────────────────────────────────────────────────────────

#if JUCE_IOS && JUCE_PLUGINHOST_AU
    /** Synchronous metadata-only refresh. Call on the JUCE message thread. */
    int refreshIOSAudioUnits(bool force = true) { return iosCatalog_.refresh(knownPlugins_, force); }
    juce::String iosAudioUnitSummary() const { return iosCatalog_.summary(); }
    juce::uint64 iosAudioUnitRevision() const noexcept { return iosCatalog_.revision(); }
   #if TARGET_OS_SIMULATOR
    juce::String iosAudioUnitProbeSummary() const { return iosCatalog_.probeSummary(); }
   #endif
#endif

    /** Scan the iOS registry or start the desktop subprocess scan. */
    void startScan(std::function<void(float, const juce::String&)> progressCb = nullptr,
                   std::function<void()> doneCb = nullptr)
    {
#if JUCE_IOS && JUCE_PLUGINHOST_AU
        refreshIOSAudioUnits();
        if (progressCb) progressCb(1.0f, "AUv3");
        if (doneCb) doneCb();
#else
        beginScan(false, std::move(progressCb), std::move(doneCb), "normal");
#endif
    }

    /** Force a full rescan (ignores cache). */
    void startFullRescan(std::function<void(float, const juce::String&)> progressCb = nullptr,
                         std::function<void()> doneCb = nullptr)
    {
#if JUCE_IOS && JUCE_PLUGINHOST_AU
        startScan(std::move(progressCb), std::move(doneCb));
#else
        cache_.clear();
        failureStore_.clear();
        knownPlugins_.clear();
        // C6-plugin-registry: suppress persistence until the rescan
        // COMPLETES. Without this, an app exit mid-scan persisted the empty
        // in-memory cache over the valid on-disk plugin database, making the
        // next launch look unscanned.
        suppressPersistenceUntilScanCompletes_ = true;
        beginScan(true, std::move(progressCb), std::move(doneCb), "full-rescan");
#endif
    }

    bool isScanning() const { return coordinator_.isScanning(); }

    /** Obj 10: Clean full rescan — wipe ALL scan state files before rescanning. */
    void cleanFullRescan(std::function<void(float, const juce::String&)> progressCb = nullptr,
                         std::function<void()> doneCb = nullptr)
    {
#if JUCE_IOS && JUCE_PLUGINHOST_AU
        startScan(std::move(progressCb), std::move(doneCb));
#else
        auto cacheFile = PluginCacheCore::getDefaultFile();
        auto failureFile = PluginScanFailureStoreCore::getDefaultFile();
        auto deadmanFile = PluginScanDeadmanCore().getFile();
        auto summaryFile = PluginScanAuditLogCore::getLogFile("scan_summary.log");
        auto hostIpcFile = PluginScanAuditLogCore::getLogFile("scan_host_ipc.log");
        auto workerEntryFile = PluginScanAuditLogCore::getLogFile("scan_worker_entry.log");
        auto workerResultsFile = PluginScanAuditLogCore::getLogFile("scan_worker_results.log");
        auto partialFile = deadmanFile.getSiblingFile("scan_results_partial.txt");
        auto startupTraceFile = PluginScanAuditLogCore::getStartupTraceFile();

        PluginScanAuditLogCore::appendStartupTrace(
            "PluginScannerCore::cleanFullRescan",
            "clean",
            cache_.getCount(),
            failureStore_.getCount(),
            "cacheFile=\"" + cacheFile.getFullPathName()
                + "\" failureFile=\"" + failureFile.getFullPathName()
                + "\" deadmanFile=\"" + deadmanFile.getFullPathName()
                + "\" partialFile=\"" + partialFile.getFullPathName()
                + "\" summaryFile=\"" + summaryFile.getFullPathName()
                + "\" hostIpcFile=\"" + hostIpcFile.getFullPathName()
                + "\" workerEntryFile=\"" + workerEntryFile.getFullPathName()
                + "\" workerResultsFile=\"" + workerResultsFile.getFullPathName()
                + "\" startupTraceFile=\"" + startupTraceFile.getFullPathName() + "\"");

        cache_.clear();
        failureStore_.clear();
        knownPlugins_.clear();
        suppressPersistenceUntilScanCompletes_ = true;

        cacheFile.deleteFile();
        failureFile.deleteFile();
        partialFile.deleteFile();
        deadmanFile.deleteFile();
        PluginScanAuditLogCore::resetLogs();

        PluginScanAuditLogCore::appendStartupTrace(
            "PluginScannerCore::cleanFullRescan",
            "clean-after-reset",
            cache_.getCount(),
            failureStore_.getCount(),
            "knownPlugins=" + juce::String(knownPlugins_.getNumTypes()));

        DBG("PluginScannerCore: all scan state wiped for clean full rescan");
        beginScan(true, std::move(progressCb), std::move(doneCb), "clean");
#endif
    }

    // ── Accessors ────────────────────────────────────────────────────────

    const juce::KnownPluginList& getKnownPlugins() const { return knownPlugins_; }
    juce::KnownPluginList&       getKnownPlugins()       { return knownPlugins_; }

    juce::AudioPluginFormatManager& getFormatManager() { return formats_.getManager(); }

    PluginCacheCore&       getCache()       { return cache_; }
    const PluginCacheCore& getCache() const { return cache_; }

    PluginScanFailureStoreCore&       getFailureStore()       { return failureStore_; }
    const PluginScanFailureStoreCore& getFailureStore() const { return failureStore_; }

    int ensureBrowserVisibleDataReady(const juce::String& caller)
    {
        auto cacheCount = cache_.getCount();
        auto knownBefore = knownPlugins_.getNumTypes();
        auto scannerId = juce::String::toHexString((juce::int64) reinterpret_cast<uintptr_t>(this));

        PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            caller + " ensureBrowserVisibleDataReady start"
                " scannerId=0x" + scannerId
                + " cacheCount=" + juce::String(cacheCount)
                + " knownBefore=" + juce::String(knownBefore)
                + " scanRunning=" + juce::String(isScanning() ? 1 : 0));

        if (knownBefore == 0 && cacheCount > 0 && !isScanning())
            browserFeed_.rebuildFromCache(cache_, knownPlugins_);

#if JUCE_IOS && JUCE_PLUGINHOST_AU
        iosCatalog_.refresh(knownPlugins_, knownBefore == 0);
#endif
        auto knownAfter = knownPlugins_.getNumTypes();
        PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            caller + " ensureBrowserVisibleDataReady end"
                " scannerId=0x" + scannerId
                + " cacheCount=" + juce::String(cache_.getCount())
                + " knownAfter=" + juce::String(knownAfter)
                + " browserFeedCount=" + juce::String(knownAfter)
                + " scanRunning=" + juce::String(isScanning() ? 1 : 0));

        return knownAfter;
    }

    void clearPluginList()
    {
        PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "PluginScannerCore::clearPluginList WIPED_GLOBAL_REGISTRY"
                " cacheCountBefore=" + juce::String(cache_.getCount())
                + " knownBefore=" + juce::String(knownPlugins_.getNumTypes()));
        knownPlugins_.clear();
        cache_.clear();
    }

    // ── Legacy serialization (forwards to cache) ─────────────────────────

    void saveToFile(const juce::File& f) const
    {
        if (auto xml = knownPlugins_.createXml())
            xml->writeTo(f);
    }

    void loadFromFile(const juce::File& f)
    {
        if (auto xml = juce::XmlDocument::parse(f))
            knownPlugins_.recreateFromXml(*xml);
    }

public:
    /** Optional callback fired with true when a scan starts and false when it ends.
     *  Wire this to MessageBoxSuppressorCore::setScanActive() so the suppressor
     *  only runs EnumWindows during active scan sessions. */
    std::function<void(bool)> onScanActiveChanged;

private:
#if JUCE_IOS && JUCE_PLUGINHOST_AU
    IOSAudioUnitCatalog            iosCatalog_;
#endif
    PluginScanFormatsCore         formats_;
    PluginScanPathsCore           paths_;
    juce::KnownPluginList          knownPlugins_;
    PluginCacheCore                cache_;
    PluginScanFailureStoreCore     failureStore_;
    PluginBrowserFeedCore          browserFeed_;
    PluginScanHostCoordinatorCore  coordinator_;
    bool                           suppressPersistenceUntilScanCompletes_ = false;
#if JUCE_IOS && JUCE_PLUGINHOST_AU
    // Unsubscribe before the catalog or live list goes away.
    std::shared_ptr<ios::AudioUnitRegistrationWatch> iosWatch_;
#endif

    void beginScan(bool forceRescan,
                   std::function<void(float, const juce::String&)> progressCb,
                   std::function<void()> doneCb,
                   const juce::String& mode)
    {
        PluginScanAuditLogCore::appendStartupTrace(
            "PluginScannerCore::startScan",
            mode,
            cache_.getCount(),
            failureStore_.getCount(),
            "knownPlugins=" + juce::String(knownPlugins_.getNumTypes())
                + " forceRescan=" + juce::String(forceRescan ? 1 : 0));

        if (coordinator_.isScanning())
            return;

        // Activate the MessageBox suppressor for the duration of this scan
        if (onScanActiveChanged) onScanActiveChanged(true);

        coordinator_.setForceRescan(forceRescan);

        // Re-seed the intrinsic APEX G10/C4/Parametric EQ/Opto 2A entries so they survive
        // full/clean rescans (the coordinator never clears the cache, but the
        // entries must exist before the scan's done-callback rebuilds the
        // browser feed).
        seedNativeG10Entry();
        hideUnfinishedC4FromBrowser();
        seedNativeParametricEQEntry();
        seedNativeOpto2AEntry();
        seedNativePrecisionC3Entry();
        seedNativeBubblegumLimiterEntry();
        seedNativeBubblegumDelayEntry();
        seedNativeReverieEntry();
        seedNativePrecisionGateEntry();
        seedNativeTuneLiveEntry();
        seedNativePreampEntry();
        seedNativeDeEsserEntry();
        seedEssentialFXEntries();
        cache_.cacheFromDescription(APEX::AutoKey::description());
        for(const auto& design:APEX::Restoration::designs)
            cache_.cacheFromDescription(APEX::Restoration::description(design));
        cache_.cacheFromDescription(APEX::Genesis::description());
        cache_.cacheFromDescription(apex::vocaltune::ApexTuneProcessor::description());

        coordinator_.startScan(
            [progressCb](const PluginScanHostCoordinatorCore::ScanProgress& p)
            {
                if (progressCb) progressCb(p.progress, p.currentPlugin);
            },
            [this, doneCb](const PluginScanHostCoordinatorCore::ScanProgress&)
            {
                suppressPersistenceUntilScanCompletes_ = false;
                browserFeed_.rebuildFromCache(cache_, knownPlugins_);
                PluginScanAuditLogCore::appendLine(
                    "plugin_ui_flow.log",
                    "PluginScannerCore::startScan done"
                        " finalCacheEntryCount=" + juce::String(cache_.getCount())
                        + " finalKnownPluginCount=" + juce::String(knownPlugins_.getNumTypes())
                        + " failureCount=" + juce::String(failureStore_.getCount()));
                savePersistentData();
                // Deactivate the suppressor now that the scan is complete
                if (onScanActiveChanged) onScanActiveChanged(false);
                if (doneCb) doneCb();
            });
    }

    /** Seed the intrinsic APEX G10 plugin into the cache. addOrUpdate()
        dedupes on path+uniqueId, so repeated calls (constructor + every
        beginScan) never create duplicate entries. The entry has no real
        filesystem path (fileModTime == 0), which is fine: the native format
        never rescans and doesPluginStillExist() is intrinsic. */
    void seedNativeG10Entry()
    {
        auto g10Desc = APEX::G10::G10NativePluginFormat::createG10Description();
        cache_.cacheFromDescription(g10Desc);
    }

    /** C4 is parked for future work. Remove its browser entry, including
        installations with an older persisted plugin cache. Keep the native
        processor and format-manager restoration path intact for old songs. */
    void hideUnfinishedC4FromBrowser()
    {
        cache_.remove("APEX::C4");
    }

    /** Seed the intrinsic APEX Parametric EQ plugin into the cache. */
    void seedNativeParametricEQEntry()
    {
        auto description = APEX::ParametricEQ::NativePluginFormat::createDescription();
        cache_.cacheFromDescription(description);
    }

    /** The unified native format also exposes Opto 2A, but merely
        registering a format is not enough to make it visible in the GUI
        browser. Seed its canonical identity into the persistent cache on
        startup AND before a user-triggered rescan, just like G10/C4/EQ. */
    void seedNativeOpto2AEntry()
    {
        APEX::Compressor::OptoProcessor prototype;
        juce::PluginDescription description;
        prototype.fillInPluginDescription(description);
        cache_.cacheFromDescription(description);
    }

    /** Precision C is a second intrinsic compressor with an independent
        identifier and persistent browser entry on startup and rescans. */
    void seedNativePrecisionC3Entry()
    {
        APEX::PrecisionC3::Processor prototype;
        juce::PluginDescription description;
        prototype.fillInPluginDescription(description);
        cache_.cacheFromDescription(description);
    }

    /** Limiter is a native in-process processor, not a disk VST. The format
        manager alone does not populate the user-facing browser: seed it on
        startup and before forced rescans without duplicating cache entries. */
    void seedNativeBubblegumLimiterEntry()
    {
        APEX::Limiter::Processor prototype;
        juce::PluginDescription description;
        prototype.fillInPluginDescription(description);
        cache_.cacheFromDescription(description);
    }

    /** Native Bubblegum Delay is not a disk plugin: seed its stable identity
        before every browser rebuild, including clean and forced rescans. */
    void seedNativeBubblegumDelayEntry()
    {
        APEX::Delay::Processor prototype;
        juce::PluginDescription description;
        prototype.fillInPluginDescription(description);
        cache_.cacheFromDescription(description);
    }

    /** Embedded Reverie persists through startup and forced rescans. */
    void seedNativeReverieEntry()
    {
        APEX::Reverie::Processor prototype;
        juce::PluginDescription description;
        prototype.fillInPluginDescription(description);
        cache_.cacheFromDescription(description);
    }

    void seedEssentialFXEntries()
    {
        for (auto kind : {APEX::EssentialFX::Kind::Wide, APEX::EssentialFX::Kind::Flanger,
                          APEX::EssentialFX::Kind::DeClick, APEX::EssentialFX::Kind::Chorus})
            cache_.cacheFromDescription(APEX::EssentialFX::descriptionFor(kind));
    }

    void seedNativeDeEsserEntry()
    {
        APEX::DeEsser::Processor prototype;
        juce::PluginDescription description;
        prototype.fillInPluginDescription(description);
        cache_.cacheFromDescription(description);
    }

    void seedNativePreampEntry()
    {
        APEX::Preamp::Processor prototype;
        juce::PluginDescription description;
        prototype.fillInPluginDescription(description);
        cache_.cacheFromDescription(description);
    }

    void seedNativePrecisionGateEntry()
    {
        APEX::Gate::Processor prototype;
        juce::PluginDescription description;
        prototype.fillInPluginDescription(description);
        cache_.cacheFromDescription(description);
    }

    // APEX Tune Live remains intrinsic, including after a clean rescan.
    void seedNativeTuneLiveEntry()
    {
        // Replace both retired browser entries even when upgrading a cached install.
        cache_.remove(APEX::TuneLive::Processor::kFileOrIdentifier);
        cache_.remove(APEX::TuneLive::Processor::kTrackingIdentifier);
        apex::v3::native::Processor prototype;
        juce::PluginDescription description;
        prototype.fillInPluginDescription(description);
        cache_.cacheFromDescription(description);
    }

    void savePersistentData()
    {
        if (suppressPersistenceUntilScanCompletes_)
        {
            PluginScanAuditLogCore::appendStartupTrace(
                "PluginScannerCore::savePersistentData",
                "suppressed",
                cache_.getCount(),
                failureStore_.getCount(),
                "knownPlugins=" + juce::String(knownPlugins_.getNumTypes()));
            return;
        }

        auto cacheFile = PluginCacheCore::getDefaultFile();
        auto failureFile = PluginScanFailureStoreCore::getDefaultFile();

        // C6-plugin-registry: never overwrite a valid on-disk database with
        // an empty in-memory list. The empty state is only ever persisted
        // deliberately (cleanFullRescan deletes the file first) — an
        // accidental in-memory wipe (or any future misuse of
        // clearPluginList) must not destroy the user's plugin database.
        if (cache_.getCount() == 0
            && cacheFile.existsAsFile()
            && cacheFile.getSize() > 0)
        {
            PluginScanAuditLogCore::appendLine(
                "plugin_ui_flow.log",
                "PluginScannerCore::savePersistentData SKIPPED_EMPTY_OVERWRITE"
                    " cacheFile=\"" + cacheFile.getFullPathName()
                    + "\" fileSize=" + juce::String(cacheFile.getSize()));
            juce::Logger::writeToLog("[PLUGIN REGISTRY] refusing to overwrite non-empty plugin database with an empty list");
            return;
        }

        cacheFile.getParentDirectory().createDirectory();
        cache_.saveToFile(cacheFile);
        failureStore_.saveToFile(failureFile);
        PluginScanAuditLogCore::appendStartupTrace(
            "PluginScannerCore::savePersistentData",
            "persist",
            cache_.getCount(),
            failureStore_.getCount(),
            "cacheFile=\"" + cacheFile.getFullPathName()
                + "\" failureFile=\"" + failureFile.getFullPathName()
                + "\" knownPlugins=" + juce::String(knownPlugins_.getNumTypes()));
        DBG("PluginScannerCore: saved " + juce::String(cache_.getCount()) + " cached, "
            + juce::String(failureStore_.getCount()) + " failed entries");
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginScannerCore)
};

} // namespace DAW
