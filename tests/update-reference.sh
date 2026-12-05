#!/bin/sh
# Refresh the test references from their source trees:
#   tests/update-reference.sh <libsigrok tree, branch hantek-6xx4> <hantek6254-linux tree>
# tests/reference/protocol.c is the driver's protocol.c up to its USB I/O
# section, which needs libsigrok itself; the rest is copied unchanged.
set -eu
LS=${1:?path to the libsigrok tree}
HL=${2:?path to the hantek6254-linux tree}
HERE=$(cd "$(dirname "$0")" && pwd)
DRV="$LS/src/hardware/hantek-6xx4"
MARKER='#define USB_TIMEOUT_MS'

grep -q "^$MARKER" "$DRV/protocol.c" || { echo "marker '$MARKER' not found in $DRV/protocol.c" >&2; exit 1; }
sed "/^$MARKER/,\$d" "$DRV/protocol.c" > "$HERE/reference/protocol.c"
cp "$DRV/protocol.h" "$HERE/reference/protocol.h"

cases=$(mktemp)
trap 'rm -f "$cases"' EXIT
python3 -B "$HL/driver-tests/gen_cases.py" > "$cases"
grep -q '^V ' "$cases" || { echo "gen_cases.py produced no vectors" >&2; exit 1; }
cat "$cases" > "$HERE/data/cases.txt"

replay_dir=$(mktemp -d)
trap 'rm -f "$cases"; rm -rf "$replay_dir"' EXIT
python3 -B "$HERE/tools/gen_replay.py" "$HL" > "$replay_dir/replay.txt"
grep -q '^V ' "$replay_dir/replay.txt" || { echo "gen_replay.py produced no vectors" >&2; exit 1; }
tar -C "$replay_dir" -cJf "$HERE/data/replay.tar.xz" replay.txt

{
	echo "reference/protocol.{c,h}: libsigrok $(git -C "$LS" rev-parse --short HEAD) ($(git -C "$LS" rev-parse --abbrev-ref HEAD)), protocol.c cut before '$MARKER'"
	echo "data/cases.txt: hantek6254-linux $(git -C "$HL" rev-parse --short HEAD), driver-tests/gen_cases.py"
	echo "data/replay.tar.xz: hantek6254-linux $(git -C "$HL" rev-parse --short HEAD), tests/tools/gen_replay.py"
} > "$HERE/SOURCE"
cat "$HERE/SOURCE"
