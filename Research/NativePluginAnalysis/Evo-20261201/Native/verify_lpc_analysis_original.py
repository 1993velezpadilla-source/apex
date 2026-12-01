#!/usr/bin/env python3
"""Original-instruction oracle for Evo LPC coefficient recursion/transforms."""
import argparse
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import platform
import struct
import subprocess
from native_trace_build import TraceBuild, add_arguments
import sys
import tempfile

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_ESP, UC_X86_REG_FPCW

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("evo_pe", HERE.parent/"analyze_evo_boundary.py")
pe_module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pe_module)
SOLVE, TO_GAIN, FROM_GAIN, TO_COEFFICIENTS = 0x10035060, 0x10035300, 0x100353c0, 0x10035480
STACK, STOP, DATA = 0x300000, 0x400000, 0x600000
SIZE = 111


def pack(values):
    return struct.pack("<111d", *values)


def cases():
    for case, order in enumerate((-1, 0, 1, 2, 3, 4, 5, 8, 17, 50, 109, 110)*3):
        correlation = [.7**i+.25*.3**i for i in range(SIZE)]
        correlation[0] += .001
        if case >= 24:
            correlation[0] = 0. if case % 2 == 0 else -1.
        elif case >= 12:
            correlation[1] = correlation[0]*1.1
        reflection = [.31*math.sin(i*.37+case) for i in range(SIZE)]
        yield order, correlation, reflection


def emulate(pe, fixtures, precision):
    result = []
    for order, correlation, reflection_input in fixtures:
        machine = Uc(UC_ARCH_X86, UC_MODE_32)
        for address, size in ((0x10035000, 0x1000), (STACK, 0x10000), (STOP, 0x1000), (DATA, 0x10000)):
            machine.mem_map(address, size)
        machine.mem_write(0x10035000, pe.read(0x10035000, 0x1000))
        machine.mem_write(STOP+16, bytes.fromhex("dbe3"))
        corr, coefficients, reflection, scratch, source, gains, restored, direct, direct_scratch = [
            DATA+i*0x1000 for i in range(9)]
        initial_a = [(i+1)*.000017 for i in range(SIZE)]
        initial_k = [(i+1)*-.000023 for i in range(SIZE)]
        initial_s = [(i+1)*.000031 for i in range(SIZE)]
        for address, data in ((corr, correlation), (coefficients, initial_a), (reflection, initial_k),
                              (scratch, initial_s), (source, reflection_input), (gains, initial_s),
                              (restored, initial_k), (direct, initial_a), (direct_scratch, initial_s)):
            machine.mem_write(address, pack(data))

        def call(address, arguments):
            machine.emu_start(STOP+16, STOP+18)
            machine.reg_write(UC_X86_REG_FPCW, 0x027f if precision == 53 else 0x037f)
            sp = STACK+0x8000
            machine.mem_write(sp, struct.pack("<I", STOP+32)+arguments)
            machine.reg_write(UC_X86_REG_ESP, sp)
            machine.emu_start(address, STOP+32, count=1000000)
            if machine.reg_read(UC_X86_REG_ESP) != sp+4:
                raise RuntimeError("Original coefficient routine cdecl boundary mismatch")
            return machine.reg_read(UC_X86_REG_EAX) & 0xff

        status = call(SOLVE, struct.pack("<i4I", order, corr, coefficients, reflection, scratch))
        call(TO_GAIN, struct.pack("<i2I", order, source, gains))
        call(FROM_GAIN, struct.pack("<i2I", order, restored, gains))
        call(TO_COEFFICIENTS, struct.pack("<i3I", order, source, direct, direct_scratch))
        result.append(struct.pack("<I", status))
        result.extend(bytes(machine.mem_read(address, SIZE*8)) for address in
                      (coefficients, reflection, scratch, gains, restored, direct, direct_scratch))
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
    fixtures = list(cases())
    original = emulate(pe, fixtures, args.precision)
    with tempfile.TemporaryDirectory(prefix="evo-lpc-analysis-") as temp:
        temp = Path(temp)
        input_path, output_path, executable = temp/"input.bin", temp/"output.bin", temp/"trace"
        data = [struct.pack("<3I", 0x414e4131, len(fixtures), args.precision)]
        for order, correlation, reflection in fixtures:
            data += [struct.pack("<i", order), pack(correlation), pack(reflection)]
        input_path.write_bytes(b"".join(data))
        build.compile(HERE/"lpc_analysis_trace.cpp", executable)
        build.run(executable, input_path, output_path)
        native = output_path.read_bytes()
    if len(original) != len(native):
        raise RuntimeError("Coefficient traces have different lengths")
    row_size = 4+7*SIZE*8
    status_mismatches = value_mismatches = 0
    first, maximum = None, 0.
    statuses = []
    for c in range(len(fixtures)):
        offset = row_size*c
        original_status, native_status = (struct.unpack_from("<I", x, offset)[0] for x in (original, native))
        statuses.append(original_status)
        status_mismatches += original_status != native_status
        for i in range(7*SIZE):
            at = offset+4+i*8
            a, b = struct.unpack_from("<d", original, at)[0], struct.unpack_from("<d", native, at)[0]
            if not math.isfinite(a) or not math.isfinite(b):
                raise RuntimeError("Nonfinite coefficient trace")
            if original[at:at+8] != native[at:at+8]:
                value_mismatches += 1
                maximum = max(maximum, abs(a-b))
                if first is None:
                    first = dict(case=c, order=fixtures[c][0], array=i//SIZE, index=i % SIZE, original=a, native=b)
    report = dict(dll_sha256=pe_module.EXPECTED, precision_bits=args.precision,
                  native_host_architecture=platform.machine(),
                  compiler=build.metadata()["compiler"],
                  cases=len(fixtures), original_statuses=statuses, status_mismatches=status_mismatches,
                  compared_binary64_values=len(fixtures)*7*SIZE, value_bit_mismatches=value_mismatches,
                  max_absolute_error=maximum, first_mismatch=first,
                  passed=status_mismatches == 0 and value_mismatches == 0,
                  routines=[hex(x) for x in (SOLVE, TO_GAIN, FROM_GAIN, TO_COEFFICIENTS)],
                  original_code_page_sha256=hashlib.sha256(pe.read(0x10035000, 0x1000)).hexdigest(),
                  oracle="Unicorn 2.1.4, supplied original bytes, no math stubs; controlled autocorrelation/reflection arrays",
                  scope="Coefficient math only; no original analysis-window builder, pitch detector, full VST or physical ARM64 parity")
    report.update(build.metadata())
    report.update(original_trace_sha256=hashlib.sha256(original).hexdigest(),
                  native_trace_sha256=hashlib.sha256(native).hexdigest())
    args.report.write_text(json.dumps(report, indent=2)+"\n")
    print(json.dumps(report))
    if not report["passed"]:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
