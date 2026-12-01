# Live Tune V3 — named VST parameter discovery (phase 23)
2026-12-01. Continuation of REA_EVO_PARAMETER_READ.md.

Verified Evo SHA-256 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Six actual local REA 6.10.1 / Ghidra 12.2 probes with private checkpoint reuse completed successfully. Search matched 11 strings; two string-address inspections found one incoming READ reference each; two source instruction inspections resolved the same containing procedure. The final function query returned complete JSON, 1053 body bytes, 243 assembly entries, zero direct callees and zero unresolved calls. The function maps a supplied index to a displayed parameter name, with a fallback for other indices. This is static name mapping, not proof of parameter units, processing semantics or runtime exposure.

Selected observed names (not a copy of implementation): Scale (1), Key (2), Detune (3), Auto retune (4), Pitch tracking (9), Audio type (10), Pitch ref (34), Humanize (61), Natural vibrato (62), Use formants (70), Throat length (71), Transpose (74). The exact mapping to modern APEX controls, especially FlexTune and A4 calibration, still requires behavioral verification. Auto retune is the observed name; its equivalence to the visible Retune Speed control is not yet established.

Evidence IDs / private JSON SHA-256:
- Search: ev_fee4241cbeda87dc9fed8631796aedd3845b23ee5e340f8ff3b4d3e45dbf7948 / ea38ba407488e19a21862c841bffac37adf9b5650a0b5e72584a171be5d34235
- Humanize reference: ev_c36e21e7a954d8244bc552b0038fa5984cadf632d31f6c4339a447d3f35013b4 / 4385241950a91d2b2b9d568324750f5bdb922aada8591bc5268d390608d09e2a
- Auto retune reference: ev_7175d98acaa47012ed0f206cae0655450330bed3cf1879f3f3a120adbbd00991 / 62a09493a3e34dba6d9be835081408a3d6474754f1256350a437c71a1dc76e2c
- Source instruction A: ev_aedffe1be899934942770dbd5e538e909ec7f25567bf5fd76f6b92b59aec028a / 655f3abe790d5976a6ae281052b4067e6472fbb49fa073de5ac2086095c3b770
- Source instruction B: ev_2b1cb82a0e5ba0d6eea37308baae50af9bdfd0a64e48eb5b4e8d680fa670d983 / 2b2896998069d42691294ea48f97a2461b5d3ef6882f7d8c1141af647e48879f
- Name function: ev_7d7d71c8a29b2eabd33235cbbf374980009cab335e9a432afc77b79286750561 / 2772507002f595eeec13678a0a260177a50f8ca7f2e5e103bbbb24b16a28723e

Next gate: use named control indices to establish observable behavior and create independent native acceptance tests. No vendor code, instruction bytes, binaries or checkpoints published. No runtime audio equivalence or native implementation established; original product source unchanged.
