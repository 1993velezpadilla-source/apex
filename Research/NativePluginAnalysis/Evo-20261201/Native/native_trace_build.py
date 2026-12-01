"""Offline verifier build/run support. Cross target uses Zig and explicit QEMU."""
import platform
import subprocess
import sys


def add_arguments(parser, custom_compiler=False):
    if not custom_compiler:
        parser.add_argument("--compiler", default="g++")
    parser.add_argument("--binary64", action="store_true")
    parser.add_argument("--native-target", choices=("host", "aarch64-linux-musl"), default="host")
    parser.add_argument("--runner", help="QEMU aarch64 static executable for cross target")


class TraceBuild:
    def __init__(self, args):
        if args.binary64 and args.precision != 53:
            raise ValueError("binary64 arithmetic requires --precision 53")
        self.args = args
        if args.native_target == "host":
            if args.runner:
                raise ValueError("--runner only applies to cross target")
            self.compiler = [args.compiler]
            self.flags = []
            self.runner = []
        else:
            if not args.binary64 or not args.runner:
                raise ValueError("aarch64 cross target requires --binary64 and --runner")
            self.compiler = [sys.executable, "-m", "ziglang", "c++"]
            self.flags = ["-target", args.native_target, "-static"]
            self.runner = [args.runner]

    def compile(self, source, executable):
        flags = self.flags + ["-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                              "-pedantic", "-ffp-contract=off"]
        if self.args.binary64:
            flags += ["-DAPEX_EVO_BINARY64=1"]
        subprocess.run(self.compiler + flags + [str(source), "-o", str(executable)], check=True)

    def run(self, executable, *arguments):
        subprocess.run(self.runner + [str(executable)] + [str(x) for x in arguments], check=True)

    def metadata(self):
        result = dict(verification_host_architecture=platform.machine(),
                      native_host_architecture=platform.machine() if not self.runner else "aarch64",
                      native_target=self.args.native_target,
                      accumulator="binary64" if self.args.binary64 else "long double",
                      compiler=subprocess.check_output(self.compiler + ["--version"], text=True).splitlines()[0],
                      fp_contract="off", execution="host process" if not self.runner else "QEMU user emulation")
        if self.runner:
            result["runner_version"] = subprocess.check_output(self.runner + ["--version"], text=True).splitlines()[0]
        return result
