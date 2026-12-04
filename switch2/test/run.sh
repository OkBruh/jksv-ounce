#!/bin/sh
# Builds and runs the host test for the Switch 2 control data parsing paths.
#
#   ./switch2/test/run.sh <control.nacp> <icon.dat> [<format1.nacp>]
#
# The first two arguments are a real control NCA dump: the NACP and one of its
# icon_<Language>.dat files. The optional third is a NACP with a DEFLATE language
# block (TitlesDataFormat 1).
# Only the parsing code is compiled here; nothing needs devkitPro.
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../.." && pwd)

if [ "$#" -lt 2 ]; then
    echo "usage: $0 <control.nacp> <icon.dat> [<format1.nacp>]" >&2
    exit 2
fi

NACP=$1
ICON=$2
FORMAT1=${3:-}

OUT=${TMPDIR:-/tmp}/jksv-switch2-control-test
${CXX:-c++} -std=c++20 -O2 -Wall -Wextra \
    -I"$ROOT/switch2/include" \
    "$HERE/control_test.cpp" \
    "$ROOT/switch2/src/nacp_block.cpp" \
    "$ROOT/switch2/src/control_blob.cpp" \
    -lz -o "$OUT"

"$OUT" "$NACP" "$ICON" ${FORMAT1:+"$FORMAT1"}
