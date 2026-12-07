# Interpreter (Stage 4 — Reserved)

This directory is reserved for the upcoming **Epsilon Interpreter**.

## Planned Responsibilities
- Runtime value representation (`integer`, `decimal`, `character`, `string`, `boolean`, `vector`)
- Environment / lexical scope frames for variables
- Expression evaluation, control flow (`if`/`elif`/`else`, `while`), I/O (`input`, `print`), and built-in statistical functions (`mean`, `median`, `mode`, `variance`)
- Runtime error reporting (division by zero, out-of-bounds vector index, invalid input conversion)

## Integration Points
When implementing Stage 4:
1. Add public headers under `include/epsilon/interpreter.h`.
2. Add source files here (`src/interpreter/*.c`) and register them in `epsilon_core` inside `CMakeLists.txt`.
3. Optionally add a standalone entrypoint `src/interpreter/interpreter_main.c` (`epsilon-interpreter`).
4. Wire `epsilon run <file.epl>` inside `src/cli/main.c` (running `lex` -> `parse` -> `semantic` -> `interpret`).
5. Add an `interpreter` test suite in `tests/run_tests.py` and register it with `CTest`.
