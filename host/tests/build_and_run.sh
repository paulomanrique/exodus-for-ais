#!/bin/sh
# Self-contained build and run for the POSIX path semantics test.
#
# This deliberately does not depend on the project's CMake build. The path functions have
# no dependencies beyond the standard library, so the test can be built and run even while
# other parts of the tree are still being ported.
set -e

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/../.." && pwd)
SUPPORT_LIBRARIES="$REPO_ROOT/Support Libraries"
BUILD_DIR="$SCRIPT_DIR/build"

CXX=${CXX:-clang++}

mkdir -p "$BUILD_DIR"

"$CXX" -std=c++17 -g -o "$BUILD_DIR/pathsemanticstest" \
	-I"$SUPPORT_LIBRARIES" \
	"$SCRIPT_DIR/PathSemanticsTest.cpp" \
	"$SUPPORT_LIBRARIES/WindowsSupport/PathFunctions.cpp"

exec "$BUILD_DIR/pathsemanticstest"
