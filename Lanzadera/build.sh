#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
root="$PWD"
rev=0a83c781678775e7fb3732d9ce47ee7621890b2a
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
git init "$work/source"
cd "$work/source"
git remote add origin https://github.com/SideStore/SideStore.git
git fetch --depth 1 origin "$rev"
git checkout --detach FETCH_HEAD
test "$(git rev-parse HEAD)" = "$rev"
git submodule update --init --recursive
python3 "$root/adapt.py"
git diff > "$root/Lanzadera.patch"
git grep -nE 'turn(Off|On)DataIfNeeded' -- '*.swift' | tee "$root/cellular-audit.txt"
make -B build
make fakesign
make ipa
python3 "$root/verify.py" SideStore.ipa
cp SideStore.ipa "$root/Lanzadera.ipa"
