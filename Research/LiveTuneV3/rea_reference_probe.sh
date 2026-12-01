#!/usr/bin/env bash
# Private reference inspection: only run on a trusted machine with licensed copies.
# Never put inputs or output reports into the public APEX repository.
set -euo pipefail
umask 077
if [[ $# != 3 ]]; then
  echo "Usage: bash $0 /path/to/Evo.dll /path/to/Pro.vst3 /private/output" >&2
  exit 2
fi
evo="$(realpath "$1")"
pro="$(realpath "$2")"
out="$(realpath -m "$3")"
root="$(git rev-parse --show-toplevel 2>/dev/null || true)"
if [[ -n "$root" && ( "$out" == "$root" || "$out" == "$root/"* ) ]]; then
  echo "Output must be outside the public checkout" >&2; exit 2
fi
test -f "$evo"; test -f "$pro"
printf '%s  %s\n' '278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5' "$evo" | sha256sum -c
printf '%s  %s\n' '38c42d0b4b260fa72e7ed4af58cb9e271cc48c9fc72372463254f040bbbf76f3' "$pro" | sha256sum -c
REA="${REA_BIN:-rea}"
mkdir -p "$out"
"$REA" --version > "$out/rea-version.txt"
"$REA" doctor --provider ghidra --json > "$out/doctor.json"
python3 - "$out/doctor.json" <<'PY'
import json,sys
d=json.load(open(sys.argv[1]))
assert any(p.get("id")=="ghidra" and p.get("available") is True for p in d["providerInspections"]), "Ghidra unavailable"
PY
for label in evo pro; do
  if [[ "$label" == evo ]]; then bin="$evo"; entry=VSTPluginMain; else bin="$pro"; entry=GetPluginFactory; fi
  "$REA" inspect-artifact "$bin" --detail summary --json > "$out/$label-inventory.json"
  "$REA" function "$bin" "$entry" --provider ghidra --json > "$out/$label-entry.json"
  python3 -m json.tool "$out/$label-entry.json" >/dev/null
done
printf 'Reference inspection complete; no plugin execution or license changes.\n'
