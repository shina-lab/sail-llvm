# Smoke-check the --dump-ast flag.
# Args (set with -D): SAILC, SRC

execute_process(
  COMMAND ${SAILC} --dump-ast ${SRC}
  OUTPUT_VARIABLE dump
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --dump-ast failed (rc=${rc})")
endif()

# Top-of-file marker, set by ast_dump for each File.
if(NOT dump MATCHES "; --- file ")
  message(FATAL_ERROR "no \"; --- file\" marker in --dump-ast output")
endif()

# Every Sail program has a `main` function. The dumper prints
# `FunDef main` for it (DeclKind followed by name).
if(NOT dump MATCHES "FunDef main")
  message(FATAL_ERROR "no \"FunDef main\" line in --dump-ast output")
endif()

# Body must contain at least one Call expression — every test program
# either prints something or invokes a builtin, both of which lower
# through ExprKind::Call.
if(NOT dump MATCHES "Call ")
  message(FATAL_ERROR "no Call expression in --dump-ast output")
endif()
