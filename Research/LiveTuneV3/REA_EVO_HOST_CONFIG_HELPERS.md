# Live Tune V3 — host configuration helper coverage (phase 20)
2026-12-01. Continuation of REA_EVO_TONAL_ADJUSTMENT.md.
Verified local Evo SHA-256: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Four actual REA 6.10.1 function queries using Ghidra 12.2 and the private checkpoint completed with exit 0 and complete JSON.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Configuration getter | 29 | 9 | 0 | 0 | 10.513 s |
| Capacity and record initialization helper | 295 | 106 | 2 | 0 | 9.580 s |
| Double-precision state reset | 29 | 7 | 0 | 0 | 9.661 s |
| Forwarding wrapper | 8 | 2 | 1 | 0 | 10.178 s |
| Total | 361 | 124 | 3 | 0 | 39.932 s |

The first returns a configured floating-point value or a fallback when the field is zero; units and control identity unknown. The second conditionally expands record storage, copies existing records, initializes new records, and updates capacity/count state. Its two direct callees are allocation/deallocation. The third initializes four double-width state fields to zero or unity; runtime role remains unknown. The fourth forwards to another helper. None establishes a user-facing Retune Speed, Humanize, or calibration mapping. Together with the previously inspected numeric conversion helper, these probes cover all five direct callees of the phase 19 host configuration candidate; the parent's one indirect call remains unresolved. No runtime parity claim.

Evidence IDs / SHA-256:
- Getter: ev_33de981933415777fee59f5c6c3cecf5a43253bf06e67edc45963f7bb09899ec / d2855dc2d0c557481971937c3075701cdc0054c925c75e9c8f75ee5a8cbbfc08
- Capacity: ev_759e9b9604023de2d39030825a927ef2acbbe0069d0b9364c2b33c359a7e205a / 8766d0cd2b9d4535362611c7bb97fdc618c39951f300778d176271a06e5b07c2
- Reset: ev_c3b7d5b15f7d4d4c0b5bcf402d5b2ac276138faf58a92a0dfd9b958099149a2e / 1cf38c0467e4bacef828d705f56050447bbed0a7f82d60d04df19a14be423ce5
- Wrapper: ev_7bc4d308f01fd9fc570ce57004e9cc134924b9a4d4a1e7dee4912161b2862f8d / f86301957d9104ea2749e8ec51d8a634568981ae56b291492fb149c3032f85f5

Next gate: observable control-to-DSP validation; static function coverage alone is insufficient. No proprietary pseudocode, instruction bytes, binaries or checkpoints published. No native implementation, reference-host audio tests or original product source changes.
