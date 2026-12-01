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
from native_trace_build import TraceBuild, add_arguments
import tempfile

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_ECX, UC_X86_REG_ESP, UC_X86_REG_FPCW

EXPECTED_DLL = "278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5"
FUNCTION = 0x10035000
NORMALIZE, RESET, PRIME = 0x10024400, 0x10024440, 0x10024450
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
    sections = []
    for i in range(count):
        start = optional+optional_size+i*40
        _, section_rva, size, raw = struct.unpack_from("<IIII", data, start+8)
        sections.append((section_rva, size, raw))
    codes = {}
    for address, length, ending in ((FUNCTION, 0x42, "c20800"), (NORMALIZE, 0x3f, "c23000"),
                                     (RESET, 0x0f, "c3"), (PRIME, 0x29, "c20800")):
        rva = address-image_base
        for section_rva, size, raw in sections:
            if section_rva <= rva and rva+length <= section_rva+size:
                code = data[raw+rva-section_rva:raw+rva-section_rva+length]
                if not code.endswith(bytes.fromhex(ending)):
                    raise ValueError(f"Unexpected original routine boundary at {address:#x}")
                codes[address] = code
                break
        else:
            raise ValueError(f"No complete file-backed code range at {address:#x}")
    return codes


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
        scale = (.5, 2., 1., 3., .001, 8., .75, 1.5)[c]
        b0, b1, b2, a1, a2 = coeff
        yield initial, (b0*scale, b1*scale, b2*scale, scale, a1*scale, a2*scale), signal


def emulate(codes, scenarios, precision):
    results = []
    for index, (initial, coeff, signal) in enumerate(scenarios):
        machine = Uc(UC_ARCH_X86, UC_MODE_32)
        pages = {address & ~0xfff for address in codes}
        for addr in sorted(pages | {STATE, STACK, STOP}):
            machine.mem_map(addr, 0x1000)
        for address, code in codes.items():
            machine.mem_write(address, code)
        machine.mem_write(STOP, bytes.fromhex("d91d")+struct.pack("<I", STOP+128))  # FSTP binary32 audio
        machine.mem_write(STOP+16, bytes.fromhex("dbe3"))  # FNINIT, original 64-bit x87 precision
        machine.emu_start(STOP+16, STOP+18)
        machine.reg_write(UC_X86_REG_FPCW, 0x027f if precision == 53 else 0x037f)
        machine.mem_write(STATE+0x10, struct.pack("<4d", *initial))
        def call(address, arguments):
            machine.mem_write(STACK, struct.pack("<I", STOP+32)+arguments)
            machine.reg_write(UC_X86_REG_ESP, STACK)
            machine.reg_write(UC_X86_REG_ECX, STATE)
            machine.emu_start(address, STOP+32, count=128)
            if machine.reg_read(UC_X86_REG_ESP) != STACK+4+len(arguments):
                raise RuntimeError("Original callee argument consumption mismatch")
        call(NORMALIZE, struct.pack("<6d", *coeff))
        if struct.unpack("<I", bytes(machine.mem_read(STATE, 4)))[0] != 10:
            raise RuntimeError("Original coefficient setter did not mark custom filter")
        if bytes(machine.mem_read(STATE+0x48, 8)) != struct.pack("<d", 1.):
            raise RuntimeError("Original denominator did not normalize a0 to one")
        results.append(bytes(machine.mem_read(STATE+0x30, 24))+bytes(machine.mem_read(STATE+0x50, 16)))
        results.append(bytes(machine.mem_read(STATE+0x10, 32)))
        if index % 3 == 0:
            call(RESET, b"")
        results.append(bytes(machine.mem_read(STATE+0x10, 32)))
        if index % 4 == 0:
            call(PRIME, struct.pack("<d", .17))
        results.append(bytes(machine.mem_read(STATE+0x10, 32)))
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
    parser.add_argument("--precision", type=int, choices=(53, 64), default=64)
    add_arguments(parser, custom_compiler=True)
    args = parser.parse_args()
    build = TraceBuild(args)
    codes = original_code(args.dll)
    scenarios = list(cases(4096))
    original = emulate(codes, scenarios, args.precision)
    here = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix="evo-biquad-") as temp:
        temp = Path(temp)
        fixture, trace, executable = temp/"fixture.bin", temp/"trace.bin", temp/"biquad_trace"
        with fixture.open("wb") as out:
            out.write(struct.pack("<3I", 0x45564f31, len(scenarios), len(scenarios[0][2])))
            for initial, coeff, signal in scenarios:
                out.write(struct.pack("<10d", *initial, *coeff))
                out.write(struct.pack(f"<{len(signal)}d", *signal))
        build.compile(here/"biquad_trace.cpp", executable)
        build.run(executable, fixture, trace, args.precision)
        native = trace.read_bytes()
    if len(original) != len(native):
        raise RuntimeError("Native/original trace size mismatch")
    original_values, native_values = [], []
    prefix_mismatches = 0
    audio_start_offsets = []
    offset = 0
    for _, _, signal in scenarios:
        prefix_mismatches += sum(original[i:i+8] != native[i:i+8]
                                 for i in range(offset, offset+136, 8))
        original_values.append(struct.unpack_from("<17d", original, offset))
        native_values.append(struct.unpack_from("<17d", native, offset))
        offset += 136
        for _ in signal:
            audio_start_offsets.append(offset)
            original_values.append(struct.unpack_from("<4df", original, offset))
            native_values.append(struct.unpack_from("<4df", native, offset))
            offset += 36
    if offset != len(original):
        raise RuntimeError("Unexpected trailing trace bytes")
    finite = all(math.isfinite(x) for record in original_values+native_values for x in record)
    maximum = max(abs(a-b) for original_row, native_row in zip(original_values, native_values)
                  for a, b in zip(original_row, native_row))
    mismatches = sum(original[i:i+8] != native[i:i+8]
                     for offset in audio_start_offsets for i in range(offset, offset+32, 8))
    audio_mismatches = sum(original[i+32:i+36] != native[i+32:i+36]
                           for i in audio_start_offsets)
    first_state = next((dict(case=row//4096, sample=row % 4096, field=field,
                             original=struct.unpack_from("<d", original, at+field*8)[0],
                             native=struct.unpack_from("<d", native, at+field*8)[0])
                        for row, at in enumerate(audio_start_offsets) for field in range(4)
                        if original[at+field*8:at+field*8+8] != native[at+field*8:at+field*8+8]), None)
    first_audio = next((dict(case=row//4096, sample=row % 4096,
                             original_bits=original[at+32:at+36].hex(),
                             native_bits=native[at+32:at+36].hex())
                        for row, at in enumerate(audio_start_offsets)
                        if original[at+32:at+36] != native[at+32:at+36]), None)
    report = {"dll_sha256": EXPECTED_DLL, "function": hex(FUNCTION),
              "native_host_architecture": platform.machine(),
              "compiler": build.metadata()["compiler"],
              "fp_contract": "off",
              "original_code_sha256": {hex(address): hashlib.sha256(code).hexdigest()
                                       for address, code in codes.items()},
              "oracle": "Unicorn 2.1.4 executes supplied x86 bytes, initialized x87 state",
              "x87_significand_precision_bits": args.precision,
              "x87_control_word": hex(0x027f if args.precision == 53 else 0x037f),
              "cases": len(scenarios), "processed_samples": len(audio_start_offsets),
              "coefficient_and_initial_history_values": len(scenarios)*17,
              "setup_bit_mismatches": prefix_mismatches,
              "binary64_state_values": len(audio_start_offsets)*4, "state_bit_mismatches": mismatches,
              "binary32_audio_values": len(audio_start_offsets), "audio_bit_mismatches": audio_mismatches,
              "max_absolute_error": maximum, "finite": finite,
              "first_state_mismatch": first_state, "first_audio_mismatch": first_audio,
              "pass": finite and prefix_mismatches == 0 and mismatches == 0 and audio_mismatches == 0,
              "scope": "Isolated filter history and binary32 output; not full plugin or hardware x87/physical ARM64 parity"}
    report.update(build.metadata())
    report.update(original_trace_sha256=hashlib.sha256(original).hexdigest(),
                  native_trace_sha256=hashlib.sha256(native).hexdigest())
    args.report.write_text(json.dumps(report, indent=2)+"\n")
    print(json.dumps(report))
    if not report["pass"]:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
