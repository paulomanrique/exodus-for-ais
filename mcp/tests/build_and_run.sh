#!/bin/sh
# Self-contained build and run for the MCP daemon's tests.
#
# Two stages, in order:
#
#   1. The JSON unit tests. These have no dependency on the emulation core, so they are
#      compiled directly here rather than through CMake, and they run first: if the wire
#      format is broken there is no point starting the daemon.
#
#   2. The scripted MCP session, which drives a real exodus-mcpd over stdio against the
#      Mega Drive module and asserts the responses. This needs the CMake build, so the
#      stage is skipped with a clear message if the daemon has not been built.
#
# Build the daemon with:
#   cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++ && ninja -C build -j2
set -e

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
MCP_DIR=$(cd "$SCRIPT_DIR/.." && pwd)
REPO_ROOT=$(cd "$MCP_DIR/.." && pwd)
BUILD_DIR="$SCRIPT_DIR/build"

CXX=${CXX:-clang++}
DAEMON=${DAEMON:-"$REPO_ROOT/build/exodus-mcpd"}
MODULE=${MODULE:-"$REPO_ROOT/Data/Modules/Sega Mega Drive 1600.xml"}

mkdir -p "$BUILD_DIR"

echo "== JSON unit tests =="
"$CXX" -std=c++17 -g -Wall -o "$BUILD_DIR/jsontest" \
	-I"$MCP_DIR" \
	"$SCRIPT_DIR/JsonTest.cpp" \
	"$MCP_DIR/Json.cpp"
"$BUILD_DIR/jsontest"

echo
echo "== Text codec unit tests =="
"$CXX" -std=c++17 -g -Wall -o "$BUILD_DIR/textcodectest" \
	-I"$MCP_DIR" \
	"$SCRIPT_DIR/TextCodecTest.cpp" \
	"$MCP_DIR/TextCodec.cpp"
"$BUILD_DIR/textcodectest"

echo
echo "== Scripted MCP session =="
if [ ! -x "$DAEMON" ]; then
	echo "  exodus-mcpd not found at $DAEMON"
	echo "  build it first: cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++ && ninja -C build -j2"
	exit 1
fi
exec python3 "$SCRIPT_DIR/session_test.py" --daemon "$DAEMON" --module "$MODULE" --repo-root "$REPO_ROOT"
