#!/bin/sh
# test_voicepack.sh -- build and run tools/test_voicepack.c (host; exit 0 = pass).
#   tools/test_voicepack.sh [voices.pak]
# Checks port/include/turok_voicepack.h's validator against crafted malformed packs (always) and a real
# pack built by tools/build_voicepack.sh (when given; the pack comes from the owner's ROM and is never
# committed). Built with ASan/UBSan when the compiler has them, so a read past a pack also fails.
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
echo 'int main(void){return 0;}' > "$T/probe.c"
${CC:-cc} $SAN "$T/probe.c" -o "$T/probe" 2>/dev/null || SAN=
${CC:-cc} -O1 -g -Wall -Wextra $SAN -I port/include tools/test_voicepack.c -o "$T/test_voicepack"
"$T/test_voicepack" "$@"
