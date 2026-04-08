add_library(sail_llvm_rt STATIC
  src/rt_io.c
  src/rt_main.c
)
target_include_directories(sail_llvm_rt PUBLIC include)
target_compile_options(sail_llvm_rt PRIVATE -O3 -Wall -Wextra)
