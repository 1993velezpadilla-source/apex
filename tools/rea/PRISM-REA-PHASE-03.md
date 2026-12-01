# Prism REA Phase 03 — 2026-12-01

Actual REA 6.10.1 / Ghidra 12.2 execution against supplied PE SHA256 b2f60a936d6949b8c0dae0342ca639df726d1c765bb6e9c0d781b8bd93ee6f4c. The first targeted function request (15-second external limit) was cancelled at cold import. REA's installed guidance confirms a smaller query still needs initial auto-analysis. Enabled private REA_GHIDRA_CHECKPOINT_DIR, with bounded 100-second external limit and 600000 ms provider startup setting.

## Completed and independently verified
| Query | Exit | REA command ms | Evidence |
|---|---:|---:|---|
| GetPluginFactory | 0 | 69853 | ev_209ff8fc59e8b761b40c523a9f0cfd48ebb14bde6724fe128248d4a8ef695a78 |
| VSTPluginMain | 0 | 9281 | ev_62623c4b9339abac6ebfdf8ab6f3f738ce2d3f52030499afc7806b390b5cde91 |

First evidence JSON SHA256 e0ee77dd2ffb7b4f9049f182ffffe1899e4bf45e7de51f63c0771da26fc1e2b5.
Second evidence JSON SHA256 a9544e9aa50e18509e459fa5d2a8070fe88ec961eb4bfbf50e7bdf2743400035.
First run created an owned Program checkpoint (16,631,501 bytes), SHA256 c57b7bbb5f81077936648ed7e0d99041af5f327aceba9a95f9e1ea4374e4d64e. Second run explicitly reported restoration of that SHA256 and no repeated auto-analysis. Raw evidence and checkpoint are private workspace files, not public repo contents; cross-session persistence beyond the current workspace not established.

Both export boundaries recovered. Factory classified as a thunk, VSTPluginMain as a non-thunk. These results do not identify DSP processing or prove runtime behavior. Original symbols/types may be incomplete (PDB unavailable). Decompiler output remains fallible; no recovered code, private binary, or proprietary visual assets committed.

Commit 83071e5dd56ac90c777d8beb98c0ac93cf92a3f2 enables private checkpoint reuse in the existing audit script. This phase did not modify or test Prism DSP. Next gate: establish measured filter, phase, dynamic/spectral, and UI behavior using a licensed host reference and independent APEX tests, then implement original changes.
