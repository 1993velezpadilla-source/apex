# Mobile project documents and portable sessions — 2026-12-14

Base: main `3c386761b0e765ff0e2b3dc18723e4c65bb4478d`.

The supplied Android screenshots show a picker-created `(invalid)` file of zero
bytes and the subsequent XML parse failure, oversized desktop recovery/automation
alerts, and a narrow sequencer graph beside fixed desktop controls.

## Cause and implementation

`MainComponent` used `FileChooser::getResult()` and a filesystem rename protocol
for native mobile project documents. Android's selector can return a
`content://` document rather than a normal file. JUCE's FileChooser documentation
requires URL results on mobile and keeping the original URL object on iOS to
retain its security bookmark. Audio import already had an Android URL-copy path.

Project open now reads selected URLs into a persistent private project directory.
Project save creates and parses its normal transactional XML candidate, publishes
through the retained document URL, closes/reopens the provider stream and compares
all bytes, then commits local project identity and dirty state. Provider failure
keeps the previous local canonical file, attempts provider rollback, and retains
an `.unsent.dawproj` recovery candidate. Providers do not universally expose atomic
replace; this is verified write/rollback, not a universal atomicity claim. Manual
save retains its existing synchronous control-thread ownership. File/media work
for opening and portable export uses one document worker, never the audio callback.

Automation confirmation and project-load errors use a bounded app-owned dialog
with wrapping text. The recovery dialog has a scrolling body, two-column mobile
buttons and display-size adaptation. Create Sequence retains its palette/DSP and
uses a full-width portrait graph, lower controls and fixed action/Accept buttons.
A compact landscape view scrolls the right controls and retains the left graph.

Multi-file imports create a new colored audio track for each successfully decoded
source. Existing tracks are not reused as successive batch destinations. A single
file can still target the selected ordinary track. The document-copy path also
retains iOS URL bookmarks. Existing WAV/MP3/FLAC/AIFF/Opus/AAC readers and progress
reporting remain the decode authority; a filename extension does not prove decoding.

## Portable format and research

n-Track's official FAQ explains that `.sgw` packs the song structure and audio
into one file: https://ntrack.com/faq.php?category=1&entry=5 . Its official manual
explains that opening the package reconstructs the song/audio working files:
https://www.ntrack.com/help/manual.html . This is public behavior, not evidence
about n-Track's private implementation.

APEX's independent `.apexzip` format is a standard ZIP containing:

- `project.dawproj`: the existing full project snapshot, including opaque plugin states.
- `manifest.xml`: `APEXPackage` version 1, media sizes and full-file FNV-1a integrity checksums.
- `Media/<index>/<filename>`: unchanged source bytes, deduplicated by original path.

The recursive `sourceFile` traversal includes clip media, inactive playlist takes
and Vocal Tune source references. Export fails on missing referenced media and
leaves prior output intact. It does not introspect proprietary plugin blobs or
bundle plugin binaries/private third-party sample libraries. Destination devices
must have compatible plugins; the existing missing-plugin handling remains in use.

ZIP writing streams media with a 64 KiB buffer. The general JUCE ZIP builder holds
whole entries in RAM, so it is not used for media packaging. ZIP64 is not emitted;
the format currently limits total expanded media to just under 2 GiB. Import checks
entry paths, symlinks, case-insensitive duplicate names, declared sizes, manifest
version and integrity checksums before preparing any editable project. Extraction
uses a unique private directory and failure cleans up that directory.

Open Project accepts `.dawproj`, `.apexzip` and ZIP containers with the required
APEX manifest. Extraction is automatic. Windows registers a per-user `.apexzip`
association and forwards project command-line paths to the same loader. Native
Android/iPad Files-app association is not added; in-app Open Project uses the native
selector on those platforms.

Android builds also apply an idempotent, pinned JUCE edit: content-provider output
uses `ContentResolver.openOutputStream(uri, "wt")`. Android's documented implicit
`w` mode may leave old trailing bytes on some providers. Explicit truncate matches
JUCE's existing file-backed AndroidDocument behavior; read-back validation and
rollback remain required. The edit is limited to the Android JNI overload/call and
is checked against the pinned source before application. Official API reference:
https://developer.android.com/reference/android/content/ContentResolver#openOutputStream(android.net.Uri,%20java.lang.String)

## Verification boundaries

`Tests/ProjectMobile` builds the production archive/document helpers and production
recovery, confirmation and sequencer components. It exercises independent-device
media relocation after original sources are removed, inactive takes, tuning paths,
opaque plugin states, duplicate media, zero-byte documents, shorter replacements,
unsafe/corrupt packages and publication failure. It captures portrait/landscape GUI
frames and checks nonzero child geometry while rotating the same sequencer instance.

`ProjectPersistenceTransactionTests` adds provider rejection/acceptance checks to
the existing inline ProjectManager save path: candidate parseability, old canonical
bytes, dirty state and project identity. Those tests use the existing snapshot hook;
they do not replace a real device/provider round trip.

The focused workflow runs on Windows/Linux. The branch also triggers the existing
full Windows and Android build workflows. A successful focused Linux run does not
certify Android SAF providers, iPad Files bookmarks, Windows file association UI or
the final full application builds; report those results separately.

## Follow-up after the empty Android document report

The pinned AndroidInputStreamWrapper returned -1 for both a normal Java
InputStream EOF and a pending JNI exception. ProjectDocumentIO intentionally
rejects negative reads. The backup therefore failed even for a newly created,
readable zero-byte document. In the pinned Android patch only clean Java EOF
becomes zero; exceptions still fail the copy. A JVM regression run using the
actual pinned read method and ProjectDocumentIO failed empty backup, existing
backup and readback before the change, passed all three after it, and rejected a
closed FileInputStream in both versions.

On iOS, the native save picker copies its starting file. Save As stages complete
XML and package export stages a validated archive before presenting Files.
Save and Save and Quit use the same document owner; cancel or failed publication
keeps the session open. On the Apple application targets the APEX document UTIs
are registered for Files/Finder. Apple builds link the pinned Opus decoder
statically. QA Android packages on this branch have separate install IDs because
the preview signing keys are disposable.

Portable insert slots can match a scanned destination VST3 by canonical class
ID, format, manufacturer and name. Unavailable inserts keep their complete slot
record and position when editing on the other device. Plugin binaries and a
vendor's external sample library remain installation dependencies.

The ProjectMobile workflow exchanges actual archives between desktop runners,
an Android DocumentsUI emulator and iPhone/iPad simulator test applications.
Its iOS sandbox document test does not certify iCloud or third-party providers.
The Apple application workflow builds the real DAW translation units separately.
