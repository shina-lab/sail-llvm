# sail-llvm

An ahead-of-time compiler for [Sail](https://github.com/rems-project/sail) that
uses LLVM as its backend. `sailc` reads `.sail` source, type-checks it, lowers
it to its own IR (SIR), and hands SIR off to LLVM to produce native object
code, which is then linked against a small C runtime to produce a normal
executable.

Sail is a domain-specific language for describing instruction-set
architectures. The repository's `test/e2e/` directory has small but
representative examples — bitfields, decoders, scattered unions, register
state, exceptions — including a tiny RISC-V R-type decoder
(`test/e2e/riscv_decode.sail`) and the start of an x86 decoder
(`test/e2e/x86_decoder.sail`).

This is an independent, from-scratch implementation, not affiliated with the
upstream Sail project. The goal is to support the full Sail language, not a
subset.

## Building

Requirements:

- A C++23 compiler (recent clang or gcc)
- CMake ≥ 3.20
- LLVM 22 development headers and libraries
- oneTBB (`libtbb-dev` on Debian/Ubuntu, `tbb-devel` on Fedora)
- `clang` on `PATH` (used as the final link driver)

If LLVM 22 is not found via `find_package`, the CMake configure step will
download `llvmorg-22.1.3` and build it once under `build/_deps/llvm/`. This
takes a while but is cached across reconfigures. To use a pre-installed LLVM,
point CMake at it with `-DLLVM_DIR=/path/to/lib/cmake/llvm`.

```sh
cmake -B build -S .
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The build produces:

- `build/sailc` — the compiler binary
- `build/runtime/sail_llvm_rt/libsail_llvm_rt.a` — the C runtime

## Using `sailc`

```
sailc [options] <input.sail>...

  -o <path>     output path
  --emit-ll     emit LLVM IR text and stop
  --emit-obj    emit an object archive (.a) and stop
  --dump-ast    print the parsed AST and stop
  --dump-sema   print the elaborated, type-checked program and stop
  --dump-sir    print SIR after lowering and stop
  --rt <lib>    path to libsail_llvm_rt.a (required when linking)
  -v            verbose
```

Compile and run the canonical hello world:

```sh
echo 'default Order dec
function main() = print_endline("hello, sail-llvm")' > hello.sail

./build/sailc --rt build/runtime/sail_llvm_rt/libsail_llvm_rt.a -o hello hello.sail
./hello
```

## Linking against `--emit-obj` output

`--emit-obj` produces a static archive (`.a`) containing the compiled Sail
code. To link it into your own program, pass it to `clang` or `gcc` after
any object files or source files that reference Sail symbols:

```sh
# Compile a Sail program to an archive
./build/sailc --emit-obj -o model.a model.sail

# Link with your C/C++ code — the archive must come after your objects
clang main.c model.a build/runtime/sail_llvm_rt/libsail_llvm_rt.a -o model
```

The archive exposes `sail_main` (the compiled entry point) and
`__sail_state_size` (the size in bytes of the register-state block). Your
code calls `sail_main` passing a pointer to an appropriately sized state
buffer.

If there are circular references between your code and the Sail archive (e.g.
your C code both calls into and is called from Sail via `extern`), use
`--whole-archive` to ensure all archive members are linked in:

```sh
clang main.c -Wl,--whole-archive model.a -Wl,--no-whole-archive rt.a -o model
```

## Pipeline

The compiler is a straightforward staged pipeline. Each stage lives in its
own directory under `src/` and can be inspected from the command line via the
matching `--dump-*` flag.

| Stage     | Source              | Inspect with   |
|-----------|---------------------|----------------|
| Lex+parse | `src/ast/`          | `--dump-ast`   |
| Type check / elaborate | `src/sema/` | `--dump-sema`  |
| SIR build (lowering)   | `src/ir/`   | `--dump-sir`   |
| LLVM codegen           | `src/codegen/` | `--emit-ll` / `--emit-obj` |
| Driver / linking       | `src/driver/` | —             |

The runtime (`runtime/sail_llvm_rt/`) is a tiny C library — just enough I/O,
program entry, and helpers for the things lowered code expects to find at
link time.

## Tests

`test/e2e/` is the bulk of the test suite: each `.sail` file contains an
`// EXPECT:` block listing the program's expected stdout. The CTest harness
builds the file with `sailc`, runs the resulting binary, and diffs against
the expected output. A few tests link against companion C files (e.g.
`extern_impl.c`, `vector_impl.c`, `struct_call.c`) to exercise the FFI path.

Run a single test with:

```sh
ctest --test-dir build -R riscv_decode -V
```
