#!/usr/bin/env python3
"""Compare gain profile remapping with actual Evo x86, including conversion helper."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import tempfile

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_ESP, UC_X86_REG_FPCW
from native_trace_build import TraceBuild, add_arguments
from verify_lpc_original import pe_module

HERE = Path(__file__).resolve().parent
FUNCTION, STATE, STACK, STOP = 0x10031fe0, 0x200000, 0x300000, 0x400000
SIZE = 110


def cases():
    rng = random.Random(0x47414931)
    for analysis_order in (2, 3, 4, 17, 50, 109, 110):
        for requested in (0, 1, 2, 3, 17, 50, 109, 110):
            for cached in (0, 1):
                for sse in (0, 1):
                    gains = [(.2+rng.random()*2) * (1 if i % 3 else -1) for i in range(SIZE)]
                    points = (0., .0000000001, .5, math.nextafter(1., 0.), 1.,
                              math.nextafter(1., 2.), float(analysis_order-2),
                              float(analysis_order-1), float(analysis_order)+.25)
                    positions = [points[i % len(points)] for i in range(SIZE)]
                    mapped = [(i+1)*.001 for i in range(SIZE)]
                    yield (analysis_order, requested, 37, cached, sse), gains, positions, mapped


def fixture(scenarios, precision):
    records = [struct.pack("<3I", 0x47414931, len(scenarios), precision)]
    for config, gains, positions, mapped in scenarios:
        records += [struct.pack("<5i", *config), struct.pack("<330d", *gains, *positions, *mapped)]
    return b"".join(records)


def original(pe, scenarios, precision):
    machine = Uc(UC_ARCH_X86, UC_MODE_32)
    machine.mem_map(0x10031000, 0x2000)
    machine.mem_write(0x10031000, pe.read(0x10031000, 0x2000))
    machine.mem_map(0x10043000, 0x1000)
    machine.mem_map(STATE, 0x10000)
    machine.mem_map(STACK, 0x10000)
    machine.mem_map(STOP, 0x1000)
    machine.mem_write(STOP+16, bytes.fromhex("dbe3"))
    result = []
    for config, gains, positions, mapped in scenarios:
        machine.emu_start(STOP+16, STOP+18)
        machine.reg_write(UC_X86_REG_FPCW, 0x027f if precision == 53 else 0x037f)
        order, count, cached_order, cached, sse = config
        for offset, value in ((0x7d38, order), (0x7d44, count), (0x7d48, cached_order)):
            machine.mem_write(STATE+offset, struct.pack("<i", value))
        machine.mem_write(STATE+0x7d40, bytes([cached]))
        machine.mem_write(0x10043124, struct.pack("<I", sse))
        for offset, values in ((0x80c0, gains), (0x8430, positions), (0x7d50, mapped)):
            machine.mem_write(STATE+offset, struct.pack("<110d", *values))
        stack = STACK+0x8000
        machine.mem_write(stack, struct.pack("<I", STOP))
        machine.reg_write(UC_X86_REG_ESP, stack)
        machine.reg_write(UC_X86_REG_ECX, STATE)
        machine.emu_start(FUNCTION, STOP, count=100000)
        if machine.reg_read(UC_X86_REG_ESP) != stack+4:
            raise RuntimeError("Original return stack mismatch")
        result += [struct.pack("<I", machine.reg_read(UC_X86_REG_EAX)),
                   bytes(machine.mem_read(STATE+0x7d48, 4))]
        result += [bytes(machine.mem_read(STATE+offset, SIZE*8)) for offset in (0x80c0, 0x8430, 0x7d50)]
    return b"".join(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--precision", type=int, choices=(53, 64), default=64)
    add_arguments(parser)
    args = parser.parse_args()
    build = TraceBuild(args)
    pe = pe_module.PE(args.dll)
    scenarios = list(cases())
    reference = original(pe, scenarios, args.precision)
    data = fixture(scenarios, args.precision)
    with tempfile.TemporaryDirectory(prefix="evo-gain-") as temp:
        temp = Path(temp)
        inp, out, executable = temp/"in.bin", temp/"out.bin", temp/"trace"
        inp.write_bytes(data)
        build.compile(HERE/"lpc_gain_trace.cpp", executable)
        build.run(executable, inp, out)
        native = out.read_bytes()
    row_size = 8+330*8
    if len(reference) != len(native) or len(reference) != len(scenarios)*row_size:
        raise RuntimeError("Gain trace size mismatch")
    mismatches = [i for i in range(len(scenarios))
                  if reference[i*row_size:(i+1)*row_size] != native[i*row_size:(i+1)*row_size]]
    report = dict(**build.metadata(), dll_sha256=pe_module.EXPECTED, function=hex(FUNCTION),
                  precision_bits=args.precision, cases=len(scenarios),
                  compared_binary64_values=len(scenarios)*330, compared_integer_values=len(scenarios)*2,
                  mismatched_records=len(mismatches), first_mismatch=mismatches[0] if mismatches else None,
                  passed=not mismatches, fixture_sha256=hashlib.sha256(data).hexdigest(),
                  original_trace_sha256=hashlib.sha256(reference).hexdigest(),
                  native_trace_sha256=hashlib.sha256(native).hexdigest(),
                  original_code_pages_sha256=hashlib.sha256(pe.read(0x10031000, 0x2000)).hexdigest(),
                  oracle="Supplied x86 instructions under Unicorn 2.1.4, including actual 0x10032cf0 SSE and x87 conversion paths; no math stubs",
                  scope="Gain remapping with prepared positions only; full window builder and pitch engine remain unported")
    args.report.write_text(json.dumps(report, indent=2)+"\n")
    print(json.dumps(report))
    if not report["passed"]:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
