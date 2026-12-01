#!/usr/bin/env bash
# APEX Prism EQ — reference audit (read-only, private evidence).
# Usage: bash tools/rea/prism-proq4-audit.sh /absolute/path/to/rea '/private/FabFilter Pro-Q 4.vst3' /private/output
# Use the certified portable REA installation, not objdump as a substitute.
# Output is intentionally external to the public repository. Do not commit
# the reference binary, recovered implementation, license data or snapshots.
# Native Prism implementation and behavioral measurements remain separate.
set -euo pipefail
umask 077
[[ $# == 3 ]] || { echo "Usage: $0 REA_EXECUTABLE REFERENCE_BINARY PRIVATE_OUTPUT" >&2; exit 64; }
rea="$(realpath "$1")"
target="$(realpath "$2")"
out="$(realpath -m "$3")"
[[ -x "$rea" && -f "$target" ]] || { echo "REA or reference unavailable" >&2; exit 66; }
root="$(git rev-parse --show-toplevel 2>/dev/null || true)"
if [[ -n "$root" && ( "$out" == "$root" || "$out" == "$root/"* ) ]]; then
  echo "Private output must be outside the repository" >&2; exit 64
fi
expected=b2f60a936d6949b8c0dae0342ca639df726d1c765bb6e9c0d781b8bd93ee6f4c
actual="$(sha256sum "$target" | cut -d' ' -f1)"
[[ "$actual" == "$expected" ]] || { echo "Reference hash mismatch" >&2; exit 65; }
mkdir -p "$out"
printf '%s\n' "$actual" > "$out/input.sha256"
"$rea" --version > "$out/rea-version.txt"
grep -Eq '(^|[^0-9])6\.10\.1([^0-9]|$)' "$out/rea-version.txt" || { echo "Unexpected REA version" >&2; exit 65; }
"$rea" doctor --provider ghidra --json > "$out/doctor.json"
"$rea" analyze --help > "$out/analyze-help.txt"
grep -q -- '--snapshot' "$out/analyze-help.txt" || { echo "Installed REA does not advertise snapshot support" >&2; exit 69; }
# Retain a completed Ghidra Program across CLI invocations; a cancelled
# initial import cannot resume and is never treated as a checkpoint.
mkdir -p "$out/checkpoints"
export REA_GHIDRA_CHECKPOINT_DIR="$out/checkpoints"
export REA_GHIDRA_STARTUP_TIMEOUT_MS="${REA_GHIDRA_STARTUP_TIMEOUT_MS:-600000}"
"$rea" analyze "$target" --provider ghidra --snapshot "$out/program.json" > "$out/analyze.stdout" 2> "$out/analyze.stderr"
test -s "$out/program.json"
printf '%s\n' 'REA snapshot generated; human review and behavioral validation still required.' > "$out/status.txt"
