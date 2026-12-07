# REA Tools integration (Windows)

Portable integration of REA Audio Universal v0.9 plus the Native Capture v0.10
candidate, with a native Windows launcher and a verified real-VST3 test matrix.

Certification: [`research/rea-tools/REA_TOOLS_CERTIFICATION.md`](../../research/rea-tools/REA_TOOLS_CERTIFICATION.md)
Machine summary: [`research/rea-tools/evidence/certification-summary.json`](../../research/rea-tools/evidence/certification-summary.json)

## Layout

- `rea-launcher.c` â€” source for `bin\rea.exe` (dispatches Node, Python, rea-agents).
- `patched\` â€” compatibility-patched REA files; see `PATCHES.md` for hashes and reasons.
- `install-rea-tools.ps1` â€” rebuilds the overlay from pristine v0.9/v0.10 sources and applies patches.
- `run-selftests.ps1` â€” runs the full selftest matrix (real Silver tests unless `-SkipReal`).
- `run-native-campaign.ps1` â€” runs a 48 kHz native Silver campaign from REA probes.
- `make-backup.ps1` / `make-backup.py` â€” functional ZIP backup (overlay + Python/Node/npm runtimes + tools + report).
- `restore-backup.py` â€” verifies tree hashes and restores a backup.
- `build-launcher.ps1` â€” compiles `rea-launcher.c` against local MSVC (byte hash depends on toolchain timestamp).

## Install / reinstall

```powershell
.\install-rea-tools.ps1 -RunSmoke
```

Defaults match the local build machine. Override `-PortableRoot`, `-V09Source`,
`-V010Source`, or `-NativeHostDir` elsewhere. The script verifies:

1. every entry in the v0.9 `SHA256SUMS.txt`;
2. pinned hashes for the five v0.10 candidate files;
3. the native host manifest hash;
4. the patched file hashes;
5. Node/Python runtime hashes and Python imports;
6. the certified `bin\rea.exe` hash (or warns when `-BuildLauncher` / `-AllowLauncherMismatch` is used).

## Run tests

```powershell
.\run-selftests.ps1
.\run-native-campaign.ps1 -Output C:\APEX_WORK\rea-tools-evidence\native-silver-rerun
```

Real tests need the authorized UADx LA-2A Silver installation at the default path.
Synthetic-only:

```powershell
.\run-selftests.ps1 -SkipReal
```

## CI

`.github/workflows/rea-tools.yml` runs on Windows: static evidence/hash checks
and an MSVC launcher build. It never loads the proprietary UADx plugin. Latest
verified runs: push `47745910432` and PR `47745915369`.

## Backup / restore

```powershell
.\make-backup.ps1
python .\restore-backup.py --zip <backup.zip> --destination <portable-root> --verify-only
python .\restore-backup.py --zip <backup.zip> --destination <portable-root> --repo-destination <repo>
```

The backup contains authorized third-party binaries (Node, Python, the native
host). Keep it local; do not upload it or publish it.
