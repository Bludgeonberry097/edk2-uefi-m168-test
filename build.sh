#!/bin/bash
# Локально и в CI: ./build.sh [DEBUG|RELEASE]
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
MODE="${1:-DEBUG}"
UP="$HERE/edk2-sprd"
REV=be70a732200f500a772a606b51c26bad9d90f7fc

if [ ! -d "$UP" ]; then
  git clone https://github.com/CodeVortax/edk2-sprd "$UP"
  git -C "$UP" checkout -q "$REV"
  git -C "$UP" submodule update --init --depth 1 Common/edk2 Common/edk2-platforms GPLDrivers/Library/SimpleInit
  git -C "$UP/Common/edk2" submodule update --init --depth 1
  # зеркало freetype на GitHub вместо gitlab.freedesktop.org
  git -C "$UP/GPLDrivers/Library/SimpleInit" config submodule.libs/freetype.url https://github.com/freetype/freetype.git
  git -C "$UP/GPLDrivers/Library/SimpleInit" submodule update --init --depth 1
fi

python3 "$HERE/port.py" "$UP"
( cd "$UP/Silicon/Spreadtrum/sc9863a/AcpiTables/BuiltIn" && for t in *.asl; do iasl -p "${t%.asl}" "$t" >/dev/null; done )
( cd "$UP" && ./build.sh --device m168 --release "$MODE" )
python3 "$HERE/pack.py" "$UP" "$MODE" "$HERE/out"
