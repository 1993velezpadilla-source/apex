#!/usr/bin/env python3
"""Trace original Evo vector averaging against fixed-storage native C++."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import platform
import random
import struct
import subprocess
from native_trace_build import TraceBuild, add_arguments
import tempfile

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_ECX, UC_X86_REG_ESP, UC_X86_REG_FPCW
from verify_lpc_original import pe_module, doubles

HERE = Path(__file__).resolve().parent
STATE, STACK, STOP = 0x200000, 0x300000, 0x400000
SUM, TABLE, HISTORY, INPUT = 0x600000, 0x610000, 0x620000, 0x630000
FUNCTION = 0x10035610
DIMENSIONS = 111
RECORD_SIZE = 16+12*DIMENSIONS*8


def scenarios():
    for window in (1, 2, 10):
        rng = random.Random(0x415647+window)
        commands = []
        for step in range(512):
            count = (0, 1, 2, 3, 4, 5, 110, 111)[(step//37) % 8]
            reset = int(step % 97 == 51)
            values = [.2*math.sin(step*.053+i*.01)+.01*rng.uniform(-1., 1.) for i in range(DIMENSIONS)]
            commands.append((count, reset, values))
        yield window, commands


def emulate(pe, fixtures, precision):
    result = []
    for window, commands in fixtures:
        machine = Uc(UC_ARCH_X86, UC_MODE_32)
        for address, size in ((0x10035000, 0x1000), (STATE, 0x1000), (STACK, 0x10000),
                              (STOP, 0x1000), (SUM, 0x1000), (TABLE, 0x1000),
                              (HISTORY, 0xa000), (INPUT, 0x1000)):
            machine.mem_map(address, size)
        machine.mem_write(0x10035000, pe.read(0x10035000, 0x1000))
        machine.mem_write(STOP+16, bytes.fromhex("dbe3"))
        machine.emu_start(STOP+16, STOP+18)
        machine.reg_write(UC_X86_REG_FPCW, 0x027f if precision == 53 else 0x037f)
        machine.mem_write(STATE, struct.pack("<8I", window, 111, SUM, TABLE, 0, 0, 0, 1))
        machine.mem_write(TABLE, struct.pack("<10I", *(HISTORY+i*0x1000 for i in range(10))))
        for count, reset, values in commands:
            machine.mem_write(INPUT, doubles(values))
            if reset:
                machine.mem_write(STATE+0x1c, b"\x01")
            sp = STACK+0x8000
            machine.mem_write(sp, struct.pack("<3I", STOP+32, INPUT, count))
            machine.reg_write(UC_X86_REG_ECX, STATE)
            machine.reg_write(UC_X86_REG_ESP, sp)
            machine.emu_start(FUNCTION, STOP+32, count=100000)
            if machine.reg_read(UC_X86_REG_ESP) != sp+12:
                raise RuntimeError("Original averaging argument cleanup mismatch")
            integers = struct.unpack("<3I", bytes(machine.mem_read(STATE+0x10, 12)))
            reset_flag = bytes(machine.mem_read(STATE+0x1c, 1))[0]
            result.append(struct.pack("<4I", *integers, reset_flag)
                          +bytes(machine.mem_read(INPUT, DIMENSIONS*8))
                          +bytes(machine.mem_read(SUM, DIMENSIONS*8))
                          +b"".join(bytes(machine.mem_read(HISTORY+i*0x1000, DIMENSIONS*8)) for i in range(10)))
    return b"".join(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--precision", type=int, choices=(53, 64), default=64)
    add_arguments(parser, custom_compiler=False)
    args = parser.parse_args()
    build = TraceBuild(args)
    pe = pe_module.PE(args.dll)
    fixtures = list(scenarios())
    original = emulate(pe, fixtures, args.precision)
    with tempfile.TemporaryDirectory(prefix="evo-frame-average-") as temp:
        temp = Path(temp)
        inp, out, executable = temp/"in.bin", temp/"out.bin", temp/"trace"
        records = [struct.pack("<4I", 0x41564731, len(fixtures), 512, args.precision)]
        for window, commands in fixtures:
            records.append(struct.pack("<I", window))
            for count, reset, values in commands:
                records.append(struct.pack("<2I", count, reset)+doubles(values))
        inp.write_bytes(b"".join(records))
        build.compile(HERE/"frame_average_trace.cpp", executable)
        build.run(executable, inp, out)
        native = out.read_bytes()
    if len(original) != len(native) or len(original) != RECORD_SIZE*512*len(fixtures):
        raise RuntimeError("Averaging trace size mismatch")
    mismatches, first, maximum = 0, None, 0.
    for row in range(512*len(fixtures)):
        at = row*RECORD_SIZE
        a, b = original[at:at+RECORD_SIZE], native[at:at+RECORD_SIZE]
        va, vb = struct.unpack_from("<1332d", a, 16), struct.unpack_from("<1332d", b, 16)
        if not all(math.isfinite(x) for x in va+vb):
            raise RuntimeError("Nonfinite average trace")
        if a != b:
            mismatches += 1
            maximum = max(maximum, max(abs(x-y) for x, y in zip(va, vb)))
            if first is None:
                first = dict(case=row//512, step=row % 512,
                             original_status=struct.unpack_from("<4I", a), native_status=struct.unpack_from("<4I", b),
                             first_value=next((i for i in range(1332) if a[16+i*8:24+i*8] != b[16+i*8:24+i*8]), None))
    report = dict(dll_sha256=pe_module.EXPECTED, function=hex(FUNCTION), precision_bits=args.precision,
                  native_host_architecture=platform.machine(),
                  compiler=build.metadata()["compiler"],
                  windows=[x[0] for x in fixtures], processed_frames=len(fixtures)*512,
                  compared_binary64_values=len(fixtures)*512*1332, state_record_mismatches=mismatches,
                  first_mismatch=first, max_absolute_error=maximum, passed=mismatches == 0,
                  original_code_page_sha256=hashlib.sha256(pe.read(0x10035000, 0x1000)).hexdigest(),
                  oracle="Unicorn 2.1.4 executes supplied bytes; no stubs",
                  scope="Vector averaging only; no complete pitch engine, host or physical ARM64 parity")
    report.update(build.metadata())
    report.update(original_trace_sha256=hashlib.sha256(original).hexdigest(),
                  native_trace_sha256=hashlib.sha256(native).hexdigest())
    args.report.write_text(json.dumps(report, indent=2)+"\n")
    print(json.dumps(report))
    if not report["passed"]:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
