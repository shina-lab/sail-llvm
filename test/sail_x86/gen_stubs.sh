#!/bin/bash
# Auto-generate weak abort-on-call stubs for every external symbol
# in the given object file that starts with __ (Sail-x86's emu-shared
# convention for runtime intrinsics it expects to be supplied by the
# host).
#
# Usage: gen_stubs.sh <input.o> > stubs.c
#
# The intent is to make a sail-x86 .o link cleanly without requiring
# the full sail-x86 emu-shared/ runtime, so we can verify that
# codegen and link both work end-to-end. Calling any stubbed symbol
# at runtime aborts with a message identifying which intrinsic was
# called — useful for spotting which features your test program
# actually exercises.
set -euo pipefail
if [ $# -ne 1 ]; then
  echo "usage: $0 <object-file>" >&2
  exit 2
fi
OBJ=$1
echo "#include <stdio.h>"
echo "#include <stdlib.h>"
nm --undefined-only "$OBJ" \
  | awk '/^ +U __/ {print $2}' \
  | sort -u \
  | while read sym; do
      # __rdtsc, __rdseed64, __rdrand64 etc. clash with clang
      # builtins. Use asm directives to define them outside the C
      # type system so we don't get a "redefinition of builtin"
      # error.
      case "$sym" in
        __rdtsc|__rdrand*|__rdseed*)
          # Weak so host_externals.c can override.
          echo "asm(\".weak $sym; $sym: ud2\");"
          ;;
        *)
          # Weak so a strong definition in host_externals.c wins.
          echo "__attribute__((weak)) void $sym(void) { fprintf(stderr, \"called $sym\\n\"); abort(); }"
          ;;
      esac
    done
