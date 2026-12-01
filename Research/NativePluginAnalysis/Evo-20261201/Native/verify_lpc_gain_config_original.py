#!/usr/bin/env python3
"""Original-instruction gain configuration, followed by actual remapping."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import struct
import tempfile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_ESP, UC_X86_REG_FPCW
from native_trace_build import TraceBuild, add_arguments
from verify_lpc_gain_original import pe_module, STATE, STACK, STOP, FUNCTION
HERE = Path(__file__).resolve().parent


def cases():
    for order in (2, 3, 4, 17, 50, 109, 110):
        for factor in (.25, .5, 1., math.nextafter(1., 0.), math.nextafter(1., 2.), 1.5, 2., 4.):
            for scale in (.5, 1., 1.5):
                if int((order-1)*factor*scale+1.001) < 2:
                    continue
                for sse in (0, 1):
                    for change_scale in (0, 1):
                        factors = (factor, .75, scale) if change_scale else (.75, scale, factor)
                        positions = [i*.003+.123 for i in range(110)]
                        gains = [1.+i*.013 for i in range(110)]
                        yield (order, sse, change_scale), factors, positions, gains


def fixture(scenarios, precision):
    records = [struct.pack('<3I', 0x47434631, len(scenarios), precision)]
    for config, factors, positions, gains in scenarios:
        records += [struct.pack('<3i3d', *config, *factors), struct.pack('<220d', *positions, *gains)]
    return b''.join(records)


def original(pe, scenarios, precision):
    machine = Uc(UC_ARCH_X86, UC_MODE_32)
    machine.mem_map(0x10031000, 0x2000)
    machine.mem_write(0x10031000, pe.read(0x10031000, 0x2000))
    machine.mem_map(0x1003c000, 0x1000)
    machine.mem_write(0x1003c000, pe.read(0x1003c000, 0x1000))
    machine.mem_map(0x10043000, 0x1000)
    machine.mem_map(STATE, 0x10000)
    machine.mem_map(STACK, 0x10000)
    machine.mem_map(STOP, 0x1000)
    machine.mem_write(STOP+16, bytes.fromhex('dbe3'))
    result = []
    def call(address, arguments=b''):
        stack = STACK+0x8000
        machine.mem_write(stack, struct.pack('<I', STOP)+arguments)
        machine.reg_write(UC_X86_REG_ESP, stack)
        machine.reg_write(UC_X86_REG_ECX, STATE)
        machine.emu_start(address, STOP, count=1000000)
        if machine.reg_read(UC_X86_REG_ESP) != stack+4+len(arguments):
            raise RuntimeError('Original stack mismatch')
    for config, factors, positions, gains in scenarios:
        machine.mem_write(STATE, bytes(0x10000))
        machine.emu_start(STOP+16, STOP+18)
        machine.reg_write(UC_X86_REG_FPCW, 0x027f if precision == 53 else 0x037f)
        order, sse, change_scale = config
        ratio, scale, value = factors
        machine.mem_write(STATE+0x7d38, struct.pack('<i', order))
        machine.mem_write(STATE+0x7d48, struct.pack('<i', 37))
        machine.mem_write(0x10043124, struct.pack('<I', sse))
        machine.mem_write(STATE+0x1200, struct.pack('<2d', ratio, scale))
        machine.mem_write(STATE+0x8430, struct.pack('<110d', *positions))
        machine.mem_write(STATE+0x80c0, struct.pack('<110d', *gains))
        call(0x10031fc0 if change_scale else 0x10031ef0, struct.pack('<d', value))
        requested = struct.unpack('<i', machine.mem_read(STATE+0x7d44, 4))[0]
        if not 2 <= requested <= 110:
            raise RuntimeError('Fixture outside typed configuration contract')
        result += [struct.pack('<4i', requested, 37, machine.mem_read(STATE+0x7d40, 1)[0], order),
                   bytes(machine.mem_read(STATE+0x1200, 16)),
                   bytes(machine.mem_read(STATE+0x8430, 880)),
                   bytes(machine.mem_read(STATE+0x80c0, 880))]
        call(FUNCTION)
        result += [struct.pack('<I', machine.reg_read(UC_X86_REG_EAX)),
                   bytes(machine.mem_read(STATE+0x7d48, 4)), bytes(machine.mem_read(STATE+0x7d50, 880))]
    return b''.join(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dll', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--precision', type=int, choices=(53,64), default=64)
    add_arguments(parser)
    args = parser.parse_args()
    build = TraceBuild(args)
    pe = pe_module.PE(args.dll)
    scenarios = list(cases())
    reference = original(pe, scenarios, args.precision)
    data = fixture(scenarios, args.precision)
    with tempfile.TemporaryDirectory(prefix='evo-gain-config-') as temp:
        temp = Path(temp)
        inp, out, executable = temp/'in.bin', temp/'out.bin', temp/'trace'
        inp.write_bytes(data)
        build.compile(HERE/'lpc_gain_config_trace.cpp', executable)
        build.run(executable, inp, out)
        native = out.read_bytes()
    row_size = 4*4+2*8+220*8+2*4+110*8
    if len(reference) != len(native) or len(reference) != row_size*len(scenarios):
        raise RuntimeError('Configuration trace size mismatch')
    differences = [i for i in range(len(scenarios)) if reference[i*row_size:(i+1)*row_size] != native[i*row_size:(i+1)*row_size]]
    report = dict(**build.metadata(), dll_sha256=pe_module.EXPECTED, precision_bits=args.precision,
                  routines=['0x10031ef0', '0x10031fc0', '0x10031fe0'], cases=len(scenarios),
                  compared_binary64_values=len(scenarios)*332, compared_integer_values=len(scenarios)*6,
                  mismatched_records=len(differences), first_mismatch=differences[0] if differences else None,
                  passed=not differences, fixture_sha256=hashlib.sha256(data).hexdigest(),
                  original_trace_sha256=hashlib.sha256(reference).hexdigest(), native_trace_sha256=hashlib.sha256(native).hexdigest(),
                  original_code_pages_sha256=hashlib.sha256(pe.read(0x10031000,0x2000)).hexdigest(),
                  original_constants_page_sha256=hashlib.sha256(pe.read(0x1003c000,0x1000)).hexdigest(),
                  oracle='Actual supplied x86 config and remapping instructions, both conversion helper paths; no math stubs',
                  scope='Valid finite positive configuration giving at least two positions; not full window builder or pitch engine')
    args.report.write_text(json.dumps(report, indent=2)+'\n')
    print(json.dumps(report))
    if not report['passed']: raise SystemExit(1)
if __name__ == '__main__': main()
