#!/usr/bin/env python3
"""Compare typed LPC stages against exact supplied Evo x86 routine bytes.

Uses controlled component state, not a Windows plugin loader or a complete
detector/retune engine. Requires unicorn==2.1.4 and GNU C++17 on x86.
"""
import argparse
import sys
import hashlib
import importlib.util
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

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("evo_pe", HERE.parent/"analyze_evo_boundary.py")
pe_module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pe_module)
RING, BANKS, ORDER = 5696, 15, 110
STATE, STACK, STOP = 0x200000, 0x300000, 0x400000
RAW, ANALYSIS, SYNTHESIS = 0x600000, 0x620000, 0x640000
CURRENT, PREVIOUS, BLEND = 0x660000, 0x670000, 0x680000
PREEMPHASIS, RESTORE, SYNTHESIZE, ROTATE = 0x100318d0, 0x10031910, 0x10031ac0, 0x10031d30
SNAPSHOT_SIZE = 16+BANKS*4+2*BANKS*ORDER*8


def doubles(values):
    return struct.pack(f"<{len(values)}d", *values)


def scenarios(count, samples):
    for case in range(count):
        rng = random.Random(0x4c5043+case)
        orders = [([0, 1, 2, 3, 4, 5, 50, 109, 110][(bank+case) % 9]) for bank in range(BANKS)]
        synthesis = [.0003*math.sin(i*.13+case)+.0001*rng.uniform(-1., 1.) for i in range(BANKS*ORDER)]
        analysis = [.0004*math.cos(i*.17+case)+.0001*rng.uniform(-1., 1.) for i in range(BANKS*ORDER)]
        raw = [.1*math.sin(i*.013+case)+.001*rng.uniform(-1., 1.) for i in range(2*RING)]
        residual = [.03*math.cos(i*.019+case) for i in range(2*RING)]
        history = [.04*math.sin(i*.017+case) for i in range(2*RING)]
        inverse_order = [0, 1, 3, 4, 5, 50, 109, 110][case % 8]
        commands = []
        mixes = (1., 0., .125, .37, .999999999)
        for i in range(samples):
            position = (case*997+i) % RING
            channel = (i//53+case) % 2
            current = (case+i//257) % BANKS
            previous = (current+BANKS-1) % BANKS
            inverse_current = (case+i//131) % BANKS
            inverse_previous = (inverse_current+BANKS-1) % BANKS
            command = (position, channel, position-64, current, previous, inverse_current, inverse_previous)
            values = (mixes[(i//19+case) % 5], mixes[(i//29+case+2) % 5],
                      .23*math.sin(i*.031+case), .017*math.cos(i*.047+case))
            commands.append((command, values))
        yield dict(orders=orders, synthesis=synthesis, analysis=analysis, raw=raw,
                   residual=residual, history=history, output=(.07, -.04),
                   configuration=(14, 13, inverse_order), mix=.37, commands=commands)


def fixture(scenarios_, samples, precision, rotations):
    records = [struct.pack("<5I", 0x4c504331, len(scenarios_), samples, precision, rotations)]
    for s in scenarios_:
        records += [struct.pack("<15i", *s["orders"])]
        records += [doubles(s[key]) for key in ("synthesis", "analysis", "raw", "residual", "history", "output")]
        records += [struct.pack("<3id", *s["configuration"], s["mix"])]
        for command, values in s["commands"]:
            records.append(struct.pack("<7i4d", *command, *values))
    return b"".join(records)


def original(pe, scenarios_, precision, rotations):
    records = []
    for s in scenarios_:
        machine = Uc(UC_ARCH_X86, UC_MODE_32)
        for address, size in ((0x10031000, 0x1000), (0x1003c000, 0x2000),
                              (STATE, 0x9000), (STACK, 0x10000), (STOP, 0x1000),
                              (CURRENT, 0x6000), (PREVIOUS, 0x6000), (BLEND, 0xc000)):
            machine.mem_map(address, size)
        for base in (RAW, ANALYSIS, SYNTHESIS):
            for channel in range(2):
                machine.mem_map(base+channel*0x10000, 0xc000)
        machine.mem_write(0x10031000, pe.read(0x10031000, 0x1000))
        machine.mem_write(0x1003c000, pe.read(0x1003c000, 0x2000))
        machine.mem_write(STATE, struct.pack("<I", 0x1003cffc))
        machine.mem_write(STOP, bytes.fromhex("d91d")+struct.pack("<I", STOP+128))
        machine.mem_write(STOP+16, bytes.fromhex("dbe3"))
        machine.emu_start(STOP+16, STOP+18)
        machine.reg_write(UC_X86_REG_FPCW, 0x027f if precision == 53 else 0x037f)
        for channel in range(2):
            for base, key in ((RAW, "raw"), (ANALYSIS, "residual"), (SYNTHESIS, "history")):
                machine.mem_write(base+channel*0x10000, doubles(s[key][channel*RING:(channel+1)*RING]))
            machine.mem_write(STATE+0x1218+channel*4, struct.pack("<I", SYNTHESIS+channel*0x10000))
            machine.mem_write(STATE+0x122c+channel*4, struct.pack("<I", ANALYSIS+channel*0x10000))
        for offset, pointer in ((0x1224, CURRENT), (0x1228, PREVIOUS), (0x1248, BLEND)):
            machine.mem_write(STATE+offset, struct.pack("<I", pointer))
        machine.mem_write(STATE+0x1238, doubles(s["output"]))
        machine.mem_write(STATE+0x7d38, struct.pack("<i", s["configuration"][2]))

        def configure_banks():
            machine.mem_write(STATE+0x124c, struct.pack("<15i", *s["orders"]))
            machine.mem_write(STATE+0x1288, doubles(s["synthesis"]))
            machine.mem_write(STATE+0x4618, doubles(s["analysis"]))
            machine.mem_write(STATE+0x11ec, struct.pack("<2i", *s["configuration"][:2]))
            machine.mem_write(STATE+0x11f8, struct.pack("<d", s["mix"]))

        def call(address, arguments, returned_float=False):
            sp = STACK+0x8000
            target = STOP if returned_float else STOP+32
            machine.mem_write(sp, struct.pack("<I", target)+arguments)
            machine.reg_write(UC_X86_REG_ECX, STATE)
            machine.reg_write(UC_X86_REG_ESP, sp)
            machine.emu_start(address, STOP+6 if returned_float else target, count=100000)
            if machine.reg_read(UC_X86_REG_ESP) != sp+4+len(arguments):
                raise RuntimeError(f"Original LPC argument boundary failed at {address:#x}")
            return bytes(machine.mem_read(STOP+128, 4)) if returned_float else b""

        configure_banks()
        for _ in range(rotations):
            call(ROTATE, b"")
            records.append(bytes(machine.mem_read(STATE+0x11ec, 8))
                           +bytes(machine.mem_read(STATE+0x11f8, 8))
                           +bytes(machine.mem_read(STATE+0x124c, 60))
                           +bytes(machine.mem_read(STATE+0x1288, BANKS*ORDER*8))
                           +bytes(machine.mem_read(STATE+0x4618, BANKS*ORDER*8)))
        configure_banks()
        for command, values in s["commands"]:
            pos, channel, slot, current, previous, inverse_current, inverse_previous = command
            normalized_slot = slot if slot >= 0 else slot+RING
            machine.mem_write(CURRENT+normalized_slot*4, struct.pack("<i", current))
            machine.mem_write(PREVIOUS+normalized_slot*4, struct.pack("<i", previous))
            machine.mem_write(BLEND+normalized_slot*8, struct.pack("<d", values[0]))
            machine.mem_write(STATE+0x11ec, struct.pack("<2i", inverse_current, inverse_previous))
            machine.mem_write(STATE+0x11f8, struct.pack("<d", values[1]))
            machine.mem_write(RAW+channel*0x10000+pos*8, struct.pack("<d", values[2]))
            call(PREEMPHASIS, struct.pack("<3I", RAW+channel*0x10000, pos, channel))
            pre = bytes(machine.mem_read(ANALYSIS+channel*0x10000+pos*8, 8))
            synth_audio = call(SYNTHESIZE, struct.pack("<d3i", values[3], pos, slot, channel), True)
            synth = bytes(machine.mem_read(SYNTHESIS+channel*0x10000+pos*8, 8))
            inverse_audio = call(RESTORE, struct.pack("<2i", pos, channel), True)
            inverse = bytes(machine.mem_read(STATE+0x1238+channel*8, 8))
            records.append(pre+synth+synth_audio+inverse+inverse_audio)
    return b"".join(records)


def compare(reference, native, scenario_count, samples, rotations):
    if len(reference) != len(native):
        raise RuntimeError("LPC native/reference trace sizes differ")
    offset, rotation_mismatches, sample_mismatches, max_error = 0, 0, 0, 0.
    first = None
    for case in range(scenario_count):
        for rotation in range(rotations):
            a, b = reference[offset:offset+SNAPSHOT_SIZE], native[offset:offset+SNAPSHOT_SIZE]
            rotation_mismatches += a != b
            if a != b and first is None:
                first = dict(case=case, rotation=rotation)
            offset += SNAPSHOT_SIZE
        for sample in range(samples):
            a, b = reference[offset:offset+32], native[offset:offset+32]
            if a != b:
                sample_mismatches += 1
                values_a, values_b = struct.unpack("<ddfdf", a), struct.unpack("<ddfdf", b)
                if first is None:
                    first = dict(case=case, sample=sample, original=values_a, native=values_b)
                max_error = max(max_error, max(abs(x-y) for x, y in zip(values_a, values_b)))
            if not all(math.isfinite(x) for x in struct.unpack("<ddfdf", a)+struct.unpack("<ddfdf", b)):
                raise RuntimeError("Nonfinite LPC component trace")
            offset += 32
    if offset != len(reference):
        raise RuntimeError("Unexpected trailing LPC trace data")
    return dict(rotation_snapshot_mismatches=rotation_mismatches,
                sample_record_mismatches=sample_mismatches, max_absolute_error=max_error,
                first_mismatch=first, passed=rotation_mismatches == 0 and sample_mismatches == 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--precision", type=int, choices=(53, 64), default=64)
    parser.add_argument("--samples", type=int, default=6144)
    add_arguments(parser, custom_compiler=False)
    args = parser.parse_args()
    build = TraceBuild(args)
    if not 1 <= args.samples <= 100000:
        raise ValueError("Expected 1..100000 samples")
    pe = pe_module.PE(args.dll)
    rotations, count = 18, 8
    scenarios_ = list(scenarios(count, args.samples))
    reference = original(pe, scenarios_, args.precision, rotations)
    with tempfile.TemporaryDirectory(prefix="evo-lpc-") as temp:
        temp = Path(temp)
        input_path, output_path, executable = temp/"input.bin", temp/"output.bin", temp/"lpc_trace"
        input_path.write_bytes(fixture(scenarios_, args.samples, args.precision, rotations))
        build.compile(HERE/"lpc_trace.cpp", executable)
        build.run(executable, input_path, output_path)
        native = output_path.read_bytes()
    result = compare(reference, native, count, args.samples, rotations)
    result.update(dll_sha256=pe_module.EXPECTED, native_host_architecture=platform.machine(),
                  compiler=build.metadata()["compiler"],
                  precision_bits=args.precision, cases=count, samples_per_case=args.samples,
                  processed_samples=count*args.samples, state_values=count*args.samples*3,
                  binary32_outputs=count*args.samples*2, rotation_snapshots=count*rotations,
                  original_routines=[hex(x) for x in (PREEMPHASIS, SYNTHESIZE, RESTORE, ROTATE, 0x100318c0)],
                  original_code_page_sha256=hashlib.sha256(pe.read(0x10031000, 0x1000)).hexdigest(),
                  oracle="Unicorn 2.1.4 executes supplied LPC bytes; controlled component state, no math stubs",
                  scope="LPC component only; no coefficient estimator, detector, pitch policy, full VST or physical ARM64 parity")
    result.update(build.metadata())
    result.update(original_trace_sha256=hashlib.sha256(reference).hexdigest(),
                  native_trace_sha256=hashlib.sha256(native).hexdigest())
    args.report.write_text(json.dumps(result, indent=2)+"\n")
    print(json.dumps(result))
    if not result["passed"]:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
