# Phase 40 — DSP state and filter configuration

Original Evo SHA-256 reverified: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Six local REA/Ghidra function queries exited zero and returned nonempty pseudocode. All six addresses were pending internal non-thunks in the phase 39 inventory.

- Detector reset helper: clears three pointed-to buffers and several persistent fields, calls a previously inspected helper.
- Detector state helper: changes two state fields; exact runtime meaning remains unverified.
- Filter configuration: trigonometric and power operations lead to a coefficient normalization routine. That recipient stores normalized coefficients. Exact filter role and audible response require runtime validation.
- Two auxiliary functions: double-width field setter and runtime power wrapper.

678 body bytes, 165 assembly entries, six direct callee records, zero unresolved call records within these six queries. These counts do not imply complete call-graph or semantic coverage. The private evidence ledger has exact addresses, evidence IDs and hashes.

Coverage against unchanged phase 39 inventory: 92/1510 individually queried internal non-thunks (6.092715%), 1418 pending, of which 51 are linked by previously queried direct callees. This is not DSP-only or behavioral coverage. Prior three unmatched addresses remain unresolved.

Private Library archive APEX/LiveTuneV3/APEX_LiveTuneV3_REA_Phase40_private.zip, ZIP integrity checked; SHA-256 bc4ad81e67bcfa78a64c360dff9727ef461f86a8701c6e2c986797489aea03b8. Continue remaining DSP-linked paths and licensed-host behavioral verification. No commercial code or raw REA evidence published. No V3 or existing product changes.