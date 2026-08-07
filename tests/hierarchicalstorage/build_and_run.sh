#!/bin/sh
# Self-contained build and run for the HierarchicalStorage XML round-trip test.
#
# This deliberately does not depend on the project's CMake build, which does not cover the
# whole tree yet. It compiles only the sources the XML layer needs, plus the system expat.
set -e

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/../.." && pwd)
SUPPORT_LIBRARIES="$REPO_ROOT/Support Libraries"
BUILD_DIR="$SCRIPT_DIR/build"

CXX=${CXX:-g++}
EXPAT_CFLAGS=$(pkg-config --cflags expat)
EXPAT_LIBS=$(pkg-config --libs expat)

mkdir -p "$BUILD_DIR"

# MarshalSupport declares template parameters which shadow enclosing template parameters, and
# GCC 15 rejects that outright. That library is being ported separately and is not what this
# test is about, so the diagnostic is turned off rather than the header being modified here.
"$CXX" -std=c++11 -Wno-template-body -Wno-unknown-pragmas -g -o "$BUILD_DIR/roundtriptest" \
	-I"$SCRIPT_DIR/stubs" \
	-I"$SUPPORT_LIBRARIES" \
	$EXPAT_CFLAGS \
	"$SCRIPT_DIR/RoundTripTest.cpp" \
	"$SUPPORT_LIBRARIES/HierarchicalStorage/HierarchicalStorageTree.cpp" \
	"$SUPPORT_LIBRARIES/HierarchicalStorage/HierarchicalStorageNode.cpp" \
	"$SUPPORT_LIBRARIES/HierarchicalStorage/HierarchicalStorageAttribute.cpp" \
	"$SUPPORT_LIBRARIES/Stream/Stream.cpp" \
	"$SUPPORT_LIBRARIES/Stream/Buffer.cpp" \
	$EXPAT_LIBS

exec "$BUILD_DIR/roundtriptest" "$REPO_ROOT"
