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
// `module` is taken by mutable reference because lowering still fills
// executable IR-side caches such as union storage types. `cpp_abi`
// receives wrapper-only layout metadata like tagged-union payload
// storage size and the LLVM-computed %ModelState byte layout that
// cpp_emit uses for C++ `static_assert(offsetof / sizeof)` checks.
EmittedModule emit_llvm(SModule &module, Interner &interner,
                        const SourceManager &sm, CppAbiMetadata *cpp_abi,
                        bool emit_cpp);

} // namespace sail

#endif
