# Semantic Analyzer (Stage 3 — Reserved)

This directory is reserved for the upcoming **Epsilon Semantic Analyzer**.

## Planned Responsibilities
- Scope & symbol table management (declarations, re-declarations, undeclared identifiers)
- Type checking across expressions, assignments (`=`, `+=`, `-=`, `*=`, `/=`, `%=`, `^=`), vector indexing, and built-in statistical functions (`mean`, `median`, `mode`, `variance`)
- Control-flow condition validation (`if` / `elif` / `while` boolean conditions)
- Structured semantic diagnostics with line numbers

## Integration Points
When implementing Stage 3:
1. Add public headers under `include/epsilon/` (e.g., `ast.h` and `semantic.h`).
2. Add source files here (`src/semantic/*.c`) and register them in `epsilon_core` inside `CMakeLists.txt`.
3. Optionally add a standalone entrypoint `src/semantic/semantic_main.c` (`epsilon-semantic`).
4. Wire `epsilon analyze <file.epl>` and chain semantic checking into `epsilon check <file.epl>` inside `src/cli/main.c`.
5. Add a `semantic` test suite in `tests/run_tests.py` and register it with `CTest`.
