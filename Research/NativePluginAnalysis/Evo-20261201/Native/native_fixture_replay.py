#!/usr/bin/env python3
"""Replay deterministic fixtures against recorded ORIGINAL instruction digests.

No supplied DLL is needed for this regression. To renew the oracle, use the
original-byte verifiers with the SHA-bound user-supplied DLL, never native output.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import tempfile

from native_trace_build import TraceBuild, add_arguments
import verify_biquad_original as biquad
import verify_lpc_original as lpc
import verify_lpc_analysis_original as analysis
import verify_frame_average_original as average
import verify_lpc_gain_original as gain
import verify_lpc_gain_config_original as gain_config

HERE = Path(__file__).resolve().parent
COMPONENTS = ("biquad", "lpc", "lpc_analysis", "frame_average", "lpc_gain", "lpc_gain_config")


def fixture(name, precision):
    if name == "lpc_gain_config":
        return gain_config.fixture(list(gain_config.cases()), precision)
    if name == "lpc_gain":
        return gain.fixture(list(gain.cases()), precision)
    if name == "biquad":
        scenarios = list(biquad.cases(4096))
        records = [struct.pack("<3I", 0x45564f31, len(scenarios), 4096)]
        for initial, coefficients, signal in scenarios:
            records += [struct.pack("<10d", *initial, *coefficients), struct.pack("<4096d", *signal)]
    elif name == "lpc":
        return lpc.fixture(list(lpc.scenarios(8, 6144)), 6144, precision, 18)
    elif name == "lpc_analysis":
        scenarios = list(analysis.cases())
        records = [struct.pack("<3I", 0x414e4131, len(scenarios), precision)]
        for order, correlation, reflection in scenarios:
            records += [struct.pack("<i", order), analysis.pack(correlation), analysis.pack(reflection)]
    else:
        scenarios = list(average.scenarios())
        records = [struct.pack("<4I", 0x41564731, len(scenarios), 512, precision)]
        for window, commands in scenarios:
            records.append(struct.pack("<I", window))
            for count, reset, values in commands:
                records.append(struct.pack("<2I", count, reset) + average.doubles(values))
    return b"".join(records)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--precision", type=int, choices=(53, 64), default=64)
    parser.add_argument("--component", choices=COMPONENTS, nargs="+", default=list(COMPONENTS))
    parser.add_argument("--report", type=Path, required=True)
    add_arguments(parser)
    args = parser.parse_args()
    build = TraceBuild(args)
    expected = json.loads((HERE/"original-trace-digests.json").read_text())
    results = []
    with tempfile.TemporaryDirectory(prefix="evo-replay-") as temp:
        temp = Path(temp)
        for name in args.component:
            baseline = expected["components"][name][str(args.precision)]
            data = fixture(name, args.precision)
            digest = hashlib.sha256(data).hexdigest()
            if digest != baseline["fixture_sha256"]:
                raise RuntimeError(f"{name}: fixture changed (including possible host libm variation); regenerate against original instructions before updating baseline")
            inp, out, executable = temp/"in.bin", temp/"out.bin", temp/"trace"
            inp.write_bytes(data)
            build.compile(HERE/f"{name}_trace.cpp", executable)
            arguments = [inp, out] + ([args.precision] if name == "biquad" else [])
            build.run(executable, *arguments)
            native_digest = hashlib.sha256(out.read_bytes()).hexdigest()
            results.append(dict(component=name, fixture_sha256=digest,
                                original_trace_sha256=baseline["original_trace_sha256"],
                                native_trace_sha256=native_digest,
                                matched=native_digest == baseline["original_trace_sha256"]))
    report = dict(**build.metadata(), precision_bits=args.precision, results=results,
                  passed=all(x["matched"] for x in results),
                  scope="Recorded original-instruction component fixtures; no whole engine, Android APK, physical-device or artifact certification")
    args.report.write_text(json.dumps(report, indent=2)+"\n")
    print(json.dumps(report))
    if not report["passed"]:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
