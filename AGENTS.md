# sail-llvm — working notes

README.md is the user-facing intro. This file is for working on the
compiler itself.

## Mindset

Writing a compiler is hard — it's not an easy project at all. Don't
rush. Stop and think before typing, especially when something feels
off or when you're tempted to work around a problem instead of
understanding it.

The goal here is a **complete, generic Sail compiler** that handles
every valid Sail program correctly, built out of clean code. Band-aids,
quick fixes, and "temporary" patches are not interesting and not
welcome. If the right fix is large or reaches into a layer you didn't
plan to touch, do the right fix anyway — a workaround that "unblocks"
something now is just deferred work accruing interest.

When your proposed fix feels like it's making something elsewhere
uglier, that's usually a signal that the real bug lives elsewhere
and you haven't found it yet. Keep digging.

## Layering

Proper layering is load-bearing in a compiler. A feature at the right
layer is small and clean; the same feature at the wrong layer needs
band-aids — code that re-derives information a previous pass already
had, or compensates for something a later pass will redo.

Use code volume as the warning signal. If you're writing a lot of
code to implement something that feels small, stop and ask whether
you're at the right layer. The answer often isn't "add more logic
here" — it's "this belongs one stage earlier (or later), and the
current code is compensating for an earlier wrong decision."

Moving existing logic between layers is not only allowed but
frequently the right answer. Don't hesitate to do it when the code
in front of you is paying interest on an earlier misplacement.

## Compatibility with the official Sail compiler

**Source-compatible C++ bindings.** Our sailc-emitted header and
object file are designed as drop-in replacements for the OCaml Sail
compiler's outputs: user C++ code that sticks to Sail-provided
macros (rather than touching GMP directly) should build and link
against either compiler's output unchanged. When editing the
emitted header or the runtime headers, preserve this property —
don't introduce symbols or macros that diverge from the upstream
surface without a clear reason.

**`int` is capped at signed 128 bits.** Sail's `int` is
arbitrary-precision in the OCaml compiler; in sailc it is `i128`.
This is an **intentional** limitation, not a bug — it is part of
how we get the compile-time and runtime speedups that justify this
project. Don't "fix" code that assumes a 128-bit `int`, don't slip
in a bigint fallback, and don't flag the gap as something to match
upstream on.

**In `--cpp` mode, sailc emits `.o` + `.h`; OCaml sail emits `.cpp` +
`.h`.** sailc uses LLVM as its backend and goes straight from its own
IR to a native object file — there is no intermediate C++ source to
pick up. This is a deliberate consequence of the LLVM pipeline, not a
missing feature. Don't treat the absence of a `.cpp` output as a bug
and don't add a C++-emitter path to match upstream; the `.o` is the
artifact you link against.

## Agent-driven project

This repo is developed primarily by coding agents, often with multiple
agents working on it concurrently. Commit and push frequently once a
change passes tests — don't sit on a pile of uncommitted work. Short,
atomic commits with clear messages are preferred over large grab-bag
commits, both because they're easier to bisect and because they
minimize the window where two agents are diverging. Before starting
non-trivial work, pull to pick up anything another agent has landed.

## Bug-fix workflow

When you find a bug in sailc, follow this order — no shortcuts:

1. Write a minimal reproducer as an e2e test under `test/e2e/` (or
   `test/errors/` if the expected outcome is a diagnostic). Keep it
   as small as you can while still triggering the bug.
2. Run the new test and **verify it fails**. A test that passes
   without the fix didn't reproduce the bug — it's easy to
   accidentally write one that exercises adjacent code. Don't skip
   this step; it's the difference between regression coverage and
   decoration.
3. Fix the compiler.
4. Run the full suite (`ctest -j$(nproc)`). Every test must pass,
   not just the new one.
5. Commit the fix and the test together.

The test locks in the fix: if a future refactor reintroduces the same
bug, the test breaks loudly. Without it, the fix is just a local
patch that anyone can undo by accident.

## Build / test loop

Working directory is `build/`. From there:

    cmake --build . -j$(nproc)   # rebuild sailc + runtime
    ctest -j$(nproc)             # full suite
    ctest -R <pat> -V            # single test + verbose output

CTest auto-discovers every `.sail` file under `test/e2e/` and
`test/errors/` via a `CONFIGURE_DEPENDS` glob — the build driver
re-runs CMake when a new file appears, so adding a test is just a
new `<name>.sail` with the right `// EXPECT:` or `// EXPECT-ERROR:`
tail. No CMakeLists edits required.

After every non-trivial change, rebuild and run the full suite before
declaring done. It's fast enough to never skip.

## Building sail-x86

`sail-x86` is the canonical big end-to-end target for sailc — the
`x86.sail_project` model is the largest realistic Sail input in
regular use, and it catches regressions the in-tree test suite misses.
When the e2e suite is green but something seems off, this build is
often the fastest way to confirm whether a real-world program is
affected.

Set `$sail_llvm` and `$sail_x86` to the respective repo checkouts
before running the commands below.

    # 1. Create the output directory for the emitted object + header.
    mkdir -p /tmp/sailc-build

    # 2. Compile the model to an object file + C++ header.
    $sail_llvm/build/sailc --cpp -O3 --mcpu=native \
        --cpp-namespace x86 \
        --cpp-class-name Model \
        --cpp-derive-from "public X86PlatformBase" \
        --c-header-include x86-platform-base.h \
        -o /tmp/sailc-build/sail_x86_model \
        $sail_x86/model/x86.sail_project

    # 3. Link with the system-emu harness.
    clang++ -std=c++20 -O3 -march=native \
        -I/tmp/sailc-build \
        -I$sail_llvm/runtime/sail_llvm_rt/include \
        -I$sail_x86/system-emu \
        -I$sail_x86/emu-shared \
        $sail_x86/system-emu/x86-system-sim.cpp \
        $sail_x86/system-emu/x86-externals.cpp \
        $sail_x86/system-emu/x86-phys-mem.cpp \
        $sail_x86/emu-shared/x86-externals-common.cpp \
        /tmp/sailc-build/sail_x86_model.o \
        $sail_llvm/build/runtime/sail_llvm_rt/libsail_llvm_rt.a \
        -lncursesw -ltinfo \
        -o /tmp/sail-x86-sailc
