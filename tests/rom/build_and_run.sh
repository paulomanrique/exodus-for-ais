#!/bin/sh
# Generates the test cartridge and drives it through both binaries.
#
# Needs the CMake build, since it runs the real exodus-probe and exodus-mcpd:
#   cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++ && ninja -C build -j2
set -e

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/../.." && pwd)
WORK_DIR="$SCRIPT_DIR/build"

PROBE=${PROBE:-"$REPO_ROOT/build/exodus-probe"}
DAEMON=${DAEMON:-"$REPO_ROOT/build/exodus-mcpd"}

echo "== Cartridge loading, end to end =="
for binary in "$PROBE" "$DAEMON"; do
	if [ ! -x "$binary" ]; then
		echo "  $binary not found"
		echo "  build it first: cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++ && ninja -C build -j2"
		exit 1
	fi
done

exec python3 "$SCRIPT_DIR/rom_test.py" \
	--probe "$PROBE" \
	--daemon "$DAEMON" \
	--work-dir "$WORK_DIR"
