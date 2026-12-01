#!/usr/bin/env python3
"""Compare the native filter port with actual supplied x86 instructions.

Requires unicorn==2.1.4 and a C++17 compiler. No Windows DLL loader, plugin
activation, GUI or other PE functions are executed. Only the isolated filter
at 0x10035000 runs against deterministic caller-supplied coefficients/history.
This oracle covers binary64 filter history, not the full Auto-Tune plugin.
"""
import argparse
import hashlib
import json
import math
import platform
from pathlib import Path
import random
import struct
import subprocess
import tempfile

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_ECX, UC_X86_REG_ESP

EXPECTED_DLL = "278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5"
FUNCTION = 0x10035000
STATE, STACK, STOP = 0x200000, 0x300000, 0x400000


def original_code(dll):
    data = dll.read_bytes()
    if hashlib.sha256(data).hexdigest() != EXPECTED_DLL:
        raise ValueError("Supplied DLL differs from the recorded Evo binary")
    pe = struct.unpack_from("<I", data, 0x3c)[0]
    if data[pe:pe+4] != b"PE\0\0":
        raise ValueError("Not a PE image")
    count = struct.unpack_from("<H", data, pe+6)[0]
    optional_size = struct.unpack_from("<H", data, pe+20)[0]
    optional = pe+24
    if struct.unpack_from("<H", data, optional)[0] != 0x10b:
        raise ValueError("Expected PE32 optional header")
    image_base = struct.unpack_from("<I", data, optional+28)[0]
    rva = FUNCTION-image_base
    for i in range(count):
        start = optional+optional_size+i*40
        _, section_rva, size, raw = struct.unpack_from("<IIII", data, start+8)
        if section_rva <= rva and rva+0x42 <= section_rva+size:
            code = data[raw+rva-section_rva:raw+rva-section_rva+0x42]
            if code[:3] != bytes.fromhex("dd4138") or code[-3:] != bytes.fromhex("c20800"):
                raise ValueError("Unexpected original filter boundaries")
            return code
    raise ValueError("Filter has no complete file-backed code range")


def cases(samples):
    coefficients = [
        (1., 0., 0., 0., 0.), (.7, 0., 0., 0., 0.),
        (.1, 0., 0., -.9, 0.), (.95, -.95, 0., -.9, 0.),
        (.03, .02, .01, -1.5, .7), (.2, .3, .5, 0., 0.),
        (.08, -.03, .01, -1.2, .5), (.0001, 0., 0., -.9999, 0.)]
    rng = random.Random(0x45564f)
    for c, coeff in enumerate(coefficients):
        initial = (0., 0., 0., 0.) if c % 2 == 0 else (.12, -.07, .09, -.02)
        signal = []
        phase = 0.
        for i in range(samples):
            phase += math.tau*(223.+31.*i/samples)/48000.
            value = .25*math.sin(phase)+.04*math.sin(2*phase)+.01*rng.uniform(-1., 1.)
            if c % 3 == 0:
                value = .7 if i == 0 else 0.
            elif c % 3 == 1 and samples//3 <= i < samples//2:
                value = 0.
            signal.append(value)
        yield initial, coeff, signal


def emulate(code, scenarios):
    results = []
    for initial, coeff, signal in scenarios:
        machine = Uc(UC_ARCH_X86, UC_MODE_32)
        for addr in (FUNCTION, STATE, STACK, STOP):
            machine.mem_map(addr, 0x1000)
        machine.mem_write(FUNCTION, code)
        machine.mem_write(STOP, bytes.fromhex("d91d")+struct.pack("<I", STOP+128))  # FSTP binary32 audio
        machine.mem_write(STOP+16, bytes.fromhex("dbe3"))  # FNINIT, original 64-bit x87 precision
        machine.emu_start(STOP+16, STOP+18)
        machine.mem_write(STATE+0x10, struct.pack("<4d", *initial))
        for offset, value in zip((0x30, 0x38, 0x40, 0x50, 0x58), coeff):
            machine.mem_write(STATE+offset, struct.pack("<d", value))
        for sample in signal:
            machine.mem_write(STACK, struct.pack("<Id", STOP, sample))
            machine.reg_write(UC_X86_REG_ESP, STACK)
            machine.reg_write(UC_X86_REG_ECX, STATE)
            machine.emu_start(FUNCTION, STOP+6, count=128)
            if machine.reg_read(UC_X86_REG_ESP) != STACK+12:
                raise RuntimeError("Original callee did not consume its double argument")
            results.append(bytes(machine.mem_read(STATE+0x10, 32))+bytes(machine.mem_read(STOP+128, 4)))
    return b"".join(results)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--compiler", default="g++")
    args = parser.parse_args()
    code = original_code(args.dll)
    scenarios = list(cases(4096))
    original = emulate(code, scenarios)
    here = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix="evo-biquad-") as temp:
        temp = Path(temp)
        fixture, trace, executable = temp/"fixture.bin", temp/"trace.bin", temp/"biquad_trace"
        with fixture.open("wb") as out:
            out.write(struct.pack("<3I", 0x45564f31, len(scenarios), len(scenarios[0][2])))
            for initial, coeff, signal in scenarios:
                out.write(struct.pack("<9d", *initial, *coeff))
                out.write(struct.pack(f"<{len(signal)}d", *signal))
        subprocess.run([args.compiler, "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-pedantic", "-ffp-contract=off", str(here/"biquad_trace.cpp"),
                        "-o", str(executable)], check=True)
        subprocess.run([str(executable), str(fixture), str(trace)], check=True)
        native = trace.read_bytes()
    if len(original) != len(native):
        raise RuntimeError("Native/original trace size mismatch")
    original_values = list(struct.iter_unpack("<4df", original))
    native_values = list(struct.iter_unpack("<4df", native))
    finite = all(math.isfinite(x) for record in original_values+native_values for x in record)
    maximum = max(abs(a-b) for original_row, native_row in zip(original_values, native_values)
                  for a, b in zip(original_row, native_row))
    mismatches = sum(original[i:i+8] != native[i:i+8]
                     for offset in range(0, len(original), 36) for i in range(offset, offset+32, 8))
    audio_mismatches = sum(original[i+32:i+36] != native[i+32:i+36]
                           for i in range(0, len(original), 36))
    report = {"dll_sha256": EXPECTED_DLL, "function": hex(FUNCTION),
              "native_host_architecture": platform.machine(),
              "compiler": subprocess.check_output([args.compiler, "--version"], text=True).splitlines()[0],
              "fp_contract": "off",
              "original_code_sha256": hashlib.sha256(code).hexdigest(),
              "oracle": "Unicorn 2.1.4 executes supplied x86 bytes, FNINIT x87 state",
              "cases": len(scenarios), "processed_samples": len(original)//36,
              "binary64_state_values": len(original)//36*4, "state_bit_mismatches": mismatches,
              "binary32_audio_values": len(original)//36, "audio_bit_mismatches": audio_mismatches,
              "max_absolute_error": maximum, "finite": finite,
              "pass": finite and mismatches == 0 and audio_mismatches == 0,
              "scope": "Isolated filter history and binary32 output; not full plugin or hardware x87/ARM64 parity"}
    args.report.write_text(json.dumps(report, indent=2)+"\n")
    print(json.dumps(report))
    if not report["pass"]:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
