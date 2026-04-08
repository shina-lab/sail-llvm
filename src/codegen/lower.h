#ifndef SAIL_CODEGEN_LOWER_H
#define SAIL_CODEGEN_LOWER_H

#include <memory>

#include "ir/sir.h"
#include "support/intern.h"

namespace llvm {
class LLVMContext;
class Module;
}  // namespace llvm

namespace sail {

// An owned LLVM module + its context. The context must outlive the
// module, so they're returned together as one value.
struct EmittedModule {
  std::unique_ptr<llvm::LLVMContext> ctx;
  std::unique_ptr<llvm::Module> mod;
};

// Build an llvm::Module from the given SModule.
EmittedModule emit_llvm(const SModule &module, Interner &interner);

}  // namespace sail

#endif
