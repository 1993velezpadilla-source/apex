#!/usr/bin/env python3
"""Export reproducible Evo DSP boundary facts and referenced data; no PE execution.

Requires the exact user-supplied DLL and the matching archived pseudocode.
Direct-call closure is incomplete wherever Ghidra left indirect calls or
unknown signatures. This is analysis input for reconstruction, not a linker.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import re
import struct

EXPECTED = "278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5"
ROOTS = (0x10035900, 0x1002f330, 0x10032070, 0x10032410,
         0x10031870, 0x10031750, 0x10030ef0)


class PE:
    def __init__(self, path):
        self.data = path.read_bytes()
        if hashlib.sha256(self.data).hexdigest() != EXPECTED:
            raise ValueError("Exact supplied Evo binary required")
        pe = struct.unpack_from("<I", self.data, 0x3c)[0]
        if self.data[pe:pe+4] != b"PE\0\0":
            raise ValueError("Invalid PE signature")
        count = struct.unpack_from("<H", self.data, pe+6)[0]
        optional = pe+24
        optional_size = struct.unpack_from("<H", self.data, pe+20)[0]
        if struct.unpack_from("<H", self.data, optional)[0] != 0x10b:
            raise ValueError("Expected PE32")
        self.base = struct.unpack_from("<I", self.data, optional+28)[0]
        self.sections = []
        for i in range(count):
            at = optional+optional_size+40*i
            name = self.data[at:at+8].split(b"\0")[0].decode("ascii")
            virtual_size, rva, size, offset = struct.unpack_from("<IIII", self.data, at+8)
            flags = struct.unpack_from("<I", self.data, at+36)[0]
            if offset+size > len(self.data):
                raise ValueError("Section exceeds supplied bytes")
            self.sections.append(dict(name=name, address=self.base+rva,
                                      virtual_size=virtual_size, raw_size=size,
                                      raw_offset=offset, executable=bool(flags & 0x20000000)))

    def section(self, address):
        return next((s for s in self.sections
                     if s["address"] <= address < s["address"]+s["raw_size"]), None)

    def read(self, address, count):
        section = self.section(address)
        if section is None or address+count > section["address"]+section["raw_size"]:
            raise ValueError(f"No complete file-backed range: {address:#x}+{count}")
        offset = section["raw_offset"]+address-section["address"]
        return self.data[offset:offset+count]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", type=Path, required=True)
    parser.add_argument("--pseudocode", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    pe = PE(args.dll)
    rows = list(csv.DictReader((args.pseudocode/"functions.tsv").open(), delimiter="\t"))
    if len(rows) != 1574 or sum(r["status"] == "pseudocode" for r in rows) != 1549:
        raise ValueError("Wrong pseudocode inventory")
    names = {int(r["address"], 16): r["name"] for r in rows}
    sources = {int(p.stem, 16): p.read_text() for p in args.pseudocode.glob("*.c")}
    facts = {}
    for address, source in sources.items():
        body = source.partition("{")[2]
        calls = sorted({int(x, 16) for x in re.findall(r"\bFUN_([0-9a-f]{8})\s*\(", body)})
        globals_ = sorted({int(x, 16) for x in re.findall(r"\b_?(?:DAT|PTR)_([0-9a-f]{8})\b", body)})
        facts[address] = dict(address=hex(address), name=names[address],
                              direct_FUN_calls=[hex(x) for x in calls],
                              globals=[hex(x) for x in globals_],
                              indirect_calls=body.count("(**(code **)") + body.count("(*pcVar"),
                              decompiler_warning_count=source.count("WARNING:"))

    def vtable(start):
        slots = []
        for index in range(256):
            target = struct.unpack("<I", pe.read(start+4*index, 4))[0]
            section = pe.section(target)
            if section is None or not section["executable"]:
                break
            slots.append(dict(offset=hex(index*4), target=hex(target),
                              function=names.get(target), pseudocode=target in sources))
        return slots

    app = vtable(0x10039634)
    dsp = vtable(0x1003cffc)
    # Independent byte checks bind navigation claims to the actual DLL.
    assert pe.read(0x10007bf9, 6) == bytes.fromhex("c70634960310")
    assert pe.read(0x100320b6, 6) == bytes.fromhex("c706fccf0310")
    assert pe.read(0x100221ad, 3) == bytes.fromhex("8b5220")
    assert pe.read(0x10006986, 6) == bytes.fromhex("8b8e9c020000")
    assert pe.read(0x1000698d, 5) == bytes.fromhex("e86eef0200")
    assert app[0x20//4]["target"] == "0x10006810"
    assert dsp[0x10//4]["target"] == "0x1002f330"

    # Resolve virtual calls only in functions whose receiver was mapped to
    # this DSP object; never apply that vtable to unrelated helper receivers.
    resolved = []
    for address in (0x10035900, 0x1002f330):
        body = sources[address].partition("{")[2]
        offsets = re.findall(r"\*param_1 \+ (0x[0-9a-f]+|\d+)\)\)\(", body)
        for text in sorted(set(offsets), key=lambda x: int(x, 0)):
            offset = int(text, 0)
            if offset % 4 == 0 and offset//4 < len(dsp):
                resolved.append(dict(caller=hex(address), offset=hex(offset),
                                     target=dsp[offset//4]["target"]))
    pending = list(ROOTS)
    closure = set()
    missing = set()
    while pending:
        address = pending.pop()
        if address in closure:
            continue
        if address not in facts:
            missing.add(address)
            continue
        closure.add(address)
        pending += [int(x, 16) for x in facts[address]["direct_FUN_calls"]]
        pending += [int(x["target"], 16) for x in resolved if x["caller"] == hex(address)]
    references = sorted({int(x, 16) for address in closure for x in facts[address]["globals"]})
    data = []
    for address in references:
        section = pe.section(address)
        if section is None:
            data.append(dict(address=hex(address), file_backed=False))
            continue
        count = min(16, section["address"]+section["raw_size"]-address)
        data.append(dict(address=hex(address), section=section["name"],
                         file_backed=True, first_bytes_hex=pe.read(address, count).hex()))
    args.output.mkdir(parents=True, exist_ok=True)
    # Preserve data sections needed to resolve arrays/constants, excluding UI
    # resource payloads and original executable code.
    for section in pe.sections:
        if section["name"] in (".rdata", ".data"):
            path = args.output/(section["name"].lstrip(".")+".bin")
            path.write_bytes(pe.read(section["address"], section["raw_size"]))
            section["exported_file"] = path.name
            section["sha256"] = hashlib.sha256(path.read_bytes()).hexdigest()
    report = dict(dll_sha256=EXPECTED, image_base=hex(pe.base), sections=pe.sections,
                  app_vtable=app, dsp_vtable=dsp, resolved_virtual_calls=resolved,
                  processing_route=["VST processReplacing 0x100221a0", "App_Effect +0x20 -> 0x10006810",
                                    "App_Effect state +0x29c -> DSP receiver",
                                    "0x10035900 wrapper -> DSP +0x10 -> 0x1002f330"],
                  roots=[hex(x) for x in ROOTS], direct_closure_count=len(closure),
                  missing_direct_calls=[hex(x) for x in sorted(missing)],
                  functions=[facts[x] for x in sorted(closure)], globals=data,
                  limitations=["FUN-call and two receiver-bound virtual-call analysis only; no complete linker closure",
                               "Inferred Ghidra signatures still require ABI reconstruction",
                               "No original plugin execution, full engine port or sound-parity result"])
    (args.output/"dsp-boundary.json").write_text(json.dumps(report, indent=2)+"\n")
    print(json.dumps(dict(direct_closure_count=len(closure), missing_direct_calls=len(missing),
                          referenced_globals=len(references), app_vtable_slots=len(app), dsp_vtable_slots=len(dsp))))


if __name__ == "__main__":
    main()
