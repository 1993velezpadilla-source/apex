# Recovered REA evidence

Target SHA256 b2f60a936d6949b8c0dae0342ca639df726d1c765bb6e9c0d781b8bd93ee6f4c.

Library originals: Prism_EQ_REA_audit_118.json, Prism_EQ_REA_audit_121.json, Prism_EQ_REA_audit_122.json, Prism_EQ_REA_audit_42.json.

118: controller spectral history; static evidence only, no proven audio-thread contention.
121: incremental task scheduling and alternating buffers; static evidence only, no proven deadline or threading behavior.
122: spectral transform configuration and window processing; static evidence only.
42: native capture adapter candidate, no real target execution in that audit.

REA integration: apex commit 1aaac6c875351b8768d27b2e54be83668c075b4d. Windows native host reference Drag-mini run 46973362720 artifact 15655319631. Full Windows backup remains local according to certification. Linux portable backup run 46671451407.

Historical hosted reference branch hayuya-studio lab/apex-prism-eq-reference-20261204, tip f3455d7313c2204a3f2a363af9b3e5261ed843be. Prior timing and tilt experiments are not new REA-native measurements.

Independent implementation must use measured external behavior as acceptance criteria. No proprietary source copying. Do not claim runtime equivalence from static observations. Missing executable and capture evidence remains a blocker.
