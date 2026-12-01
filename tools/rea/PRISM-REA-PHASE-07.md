# Prism REA Phase 07 — direct slope editing
Target SHA256 b2f60a936d6949b8c0dae0342ca639df726d1c765bb6e9c0d781b8bd93ee6f4c.
REA 6.10.1 / Ghidra 12.2, checkpoint restored (c57b7bbb5f81077936648ed7e0d99041af5f327aceba9a95f9e1ea4374e4d64e).
Executed search regex slope|brickwall, strings, Ghidra provider; exit 0, 9880 ms, 22 matches.
Evidence ID ev_d8daa0c3e5edfd42adc470b3072215fe6906a27e71c1b5bf9f9e082994a807e6; JSON SHA256 34eeab2be3101751c96ca4876a59b94ff91ad4e38bd042dbe1cefbddcbe9fb43.
Embedded descriptions at 0x18022cbf0 and 0x18022cdd0 establish fixed choices for normal drag/wheel, fractional choices with Shift, menu fixed choices and fractional slider, and separate brickwall cut mode. These are UI descriptions, not proof of filter implementation or measured response.

APEX commits:
- 5f3d6e4fd2e88412defeabeb03f5a4f6319f8baf: native slope button, direct drag and wheel, snap and fractional gestures using existing hosted cut slope parameters.
- f52cb8be14301e509990aa67eed4f58b6b7f1488: gesture closure before selection, reset, undo/redo and A/B restore.
- dae20424e46602a7206d8c661bfec43937aa0158: helper-level regression tests for snapping, fractional values, range limits, undo/redo, selection safety and incompatible filter shape.
APEX decisions: 12 px per preset step, 0.1 dB/oct per fine-drag pixel, vertical or horizontal movement; these sensitivities are independent design choices, not measured equivalence. Existing fractional menu stays available; a dedicated continuous slider inside the popup is still missing, especially for mobile without modifiers. The direct edit currently supports cut shapes only. No genuine brickwall DSP added. No reference code or assets copied. Compilation, test execution, native pointer/wheel dispatch and device verification remain pending. Private raw evidence is not committed.
