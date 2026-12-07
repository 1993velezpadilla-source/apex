# REA Tools compatibility patches

These files are applied to the **active integration copy** at
`<portable>\extensions\audio\`. The pristine upstream copies under
`extensions\audio\source-v0.9\` are not modified.

| File | Upstream SHA-256 | Patched SHA-256 | Why |
|---|---|---|---|
| `audio-render.py` | `e979ceda7a51bb9157b2ad67e3d80774c1f459cad6f957ffb98fb97ec425b242` | `e3ada700df9029899473408de271b53b51dd1cb85d6c3d3cfccb84a479ed789b` | Pedalboard 0.9.23 cannot scan a Windows `.vst3` **bundle directory**; resolve `Contents/x86_64-win/*.vst3` before `pb.load_plugin`. The manifest still hashes the whole bundle. |
| `audio-suite.py` | `2959e0bed74d0f667039f34e9f4719ed0849db9730abd65519f9ca5b1d51c77f` | `d7b3c68cef5423a3b1d48bf530d1d13956111b0374cf3c293cf0837dc8f1c29b` | UADx prints `General@info`, `UAPW@info`, and timer diagnostics to stdout after the JSON report. Parse the first JSON object and tolerate trailing text. |
| `audio-campaign.py` | `2f17a318df4aa0ed425510ab1a791acce7da7458fa6ad82e16a1c4483b750519` | `9f6af048bb028d74a2c7f7c3e4f830572bbfc5c607177683e30b411767191f16` | Bundled Node path is `runtime/node-win-x64/node.exe` on Windows. Prefer it, then fall back to `runtime/node/bin/node`. |
| `selftest-render.py` | `1eea04cb797c579a34f678ef783c821ab5f17e4d08affa6c5562394976f0765a` | `71756d97c2507a8ecf25e936e4b8f51889791a27d5fc4be490b725d178e776ea` | The upstream negative test expected a Linux-only rejection message. On Windows, assert the invalid module is rejected with a non-zero exit and no output directory. |
| `selftest-host-check.py` | `97f5c519a3eeaec1114b64130ca30afddb44d64c0108d12934ffad2794a0ced5` | `1ea6a9acbddb2f31f5432d23db883e9b04d9243af4ac2342505dfbe70e6e82a3` | Windows VST3 is a directory bundle; the test's `sha()` only handled files and raised `PermissionError`. Add recursive directory hashing, and require real Windows VST3 verification (4 captures, 2 real checks, original untouched). |
| `selftest-campaign.py` | `6fc90e34702d38d87f5c63071219fd8c23b2e4e86a48e2012c80c953fd896afc` | `95eec3ef47c2a4007fd242e4eb7c1bbf091c9c6a20084eed1c608c2d78d84b3f` | Same bundle-hash fix; Windows branch now runs a real 6-capture eq campaign and requires `complete` and `windows_vst3_verified`. |
| `rea-audio.cmd` | `a5f52674440bac4bbb796614fbb3b43c1300ac89233cc7a91255c942ccaef60f` | `b5432615736598389c3dbc26be3cb147f245edfc4426a2953ad0fe93205183f0` | Manual wrapper points at the embedded Python instead of a machine-local `.venv`. The packaged launcher does not depend on this file. |

## Verification commands

```powershell
# Compare the active file against the pristine upstream copy
Get-FileHash <portable>\extensions\audio\audio-render.py -Algorithm SHA256
Get-FileHash <portable>\extensions\audio\source-v0.9\audio-render.py -Algorithm SHA256
```

`tools/rea-tools/patched/SHA256SUMS.txt` pins the repo copies. The installer
verifies every patched file before copying it.

## Not patched

- No DSP, parameter mapping, latency reporting, activation, or licensing logic was modified.
- The upstream `source-v0.9` and `source-v0.10-candidate` trees remain byte-identical to their deliveries (except extracted-file metadata).
