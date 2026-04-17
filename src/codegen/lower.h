#ifndef SAIL_CODEGEN_LOWER_H
#define SAIL_CODEGEN_LOWER_H

#include <memory>

#include "codegen/cpp_abi.h"
#include "ir/sir.h"
#include "support/intern.h"
#include "support/source_manager.h"

namespace llvm {
class LLVMContext;
class Module;
} // namespace llvm

namespace sail {

// An owned LLVM module + its context. The context must outlive the
// module, so they're returned together as one value.
struct EmittedModule {
  std::unique_ptr<llvm::LLVMContext> ctx;
  std::unique_ptr<llvm::Module> mod;
};

// Build an llvm::Module from the given SModule. The SourceManager is
// used to attach DWARF debug-info metadata (DICompileUnit / DIFile /
// DISubprogram / DILocation) so generated objects can be inspected with
// addr2line, gdb, ASan, etc.
//
// `module` is taken by mutable reference because the lowering pass
// records the LLVM-computed byte layout of %ModelState back onto
// `module.state_layout`, which the wrapper-emit pass downstream
// uses to stamp matching `static_assert(offsetof / sizeof)` lines
// into the generated C++ header. `cpp_abi` receives wrapper-only
// layout details such as tagged-union payload storage size.
EmittedModule emit_llvm(SModule &module, Interner &interner,
                        const SourceManager &sm, CppAbiMetadata *cpp_abi);

} // namespace sail

#endif
