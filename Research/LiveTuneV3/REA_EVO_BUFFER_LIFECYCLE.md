# Live Tune V3 — buffer lifecycle and computed-call validation
2026-12-01. Continuation of REA_EVO_BLOCK_BOUNDARY.md.

Actual local REA 6.10.1 / Ghidra 12.2 queries on the Evo reference using the private checkpoint.

| Probe | Exit | REA time | Result |
|---|---:|---:|---|
| Block auxiliary function | 0 | 9.298 s | 222 body bytes, 86 assembly entries, 2 resolved allocator callees, 1 unresolved indirect call |
| First previously unresolved call instruction | 0 | 9.763 s | Computed register call, no direct destination |
| Second previously unresolved call instruction | 0 | 9.149 s | Computed register call, no direct destination |

The auxiliary routine conditionally reallocates four buffers when requested capacity increases. This is static evidence of allocation behavior, not evidence that allocation occurs on every block or causes audible discontinuities. For an independently implemented APEX engine, require scratch storage prepared outside the audio callback and deterministic handling of block sizes above prepared capacity. The two previously unresolved destinations remain unresolved; successfully decoding their instructions does not resolve runtime targets.

Private evidence identifiers / SHA-256:
- Auxiliary: ev_af0b43908ed60f3cd24ac16607dda0592d785c53e28a1df084bdf47691151cc2 / ca81a77a40a250c5c83921eaa151e511dad79ec150ddf9aa524c180876b7223b
- First call: ev_4f2b89c5a4335a46a61ee0fc7ed5baa35622ca03b3b2dd5bd8e8d9011b11c401 / daca5263b12604db5e5ffdbe7045274b0a15e6a4b98e895786d092762b544647
- Second call: ev_d1b126240b5cd83a52496694072e59e9fbc14df187b9e96da1cb7fd7e1d49d7b / 7eb80283e2edc95b99016a2eaf094cdaaa64758123d6171cfe268d2f12c0282b

No extracted vendor code or binary published. No pitch algorithm identified or implemented. No runtime audio parity established. No APEX product source changed.
