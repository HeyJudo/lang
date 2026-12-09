# Epsilon Language Architecture

Epsilon is organized as a modular C11 toolchain built with CMake. Each compiler/interpreter stage lives in its own module with one-way dependencies so stages can be built, tested, and evolved independently while sharing common definitions.

## Pipeline & Dependency Flow

```text
common (token.h / token.c / parse_tree.h / console.c)
  ▲
lexer (src/lexer/)               ──▶ Symbol Table.txt  (Stage 1 — implemented)
  ▲
parser (src/parser/)             ──▶ Parse Tree.txt + in-memory Parse Tree (Stage 2 — implemented)
  ▲
semantic (src/semantic/)         ──▶ Decorated Parse Tree + Semantic Output.txt (Stage 3 — implemented)
  ▲
interpreter (src/interpreter/)   ──▶ Program output       (Stage 4 — implemented)
  ▲
cli (src/cli/main.c)             ──▶ Unified `epsilon` CLI
```

## Targets Built by CMake

| Target | Source(s) | Purpose |
|---|---|---|
| `epsilon_core` (static lib) | `src/common/token.c`, `src/common/console.c`, `src/lexer/lexer.c`, `src/parser/parser.c`, `src/semantic/semantic.c`, `src/interpreter/interpreter.c` | Reusable C library shared by every CLI and future stage |
| `epsilon` | `src/cli/main.c` + `epsilon_core` | Unified driver (`lex`, `parse`, `analyze`, `check`, `run`) |
| `epsilon-lexer` | `src/lexer/lexer_main.c` + `epsilon_core` | Standalone lexical analyzer (`<file.epl>` -> `Symbol Table.txt`) |
| `epsilon-parser` | `src/parser/parser_main.c` + `epsilon_core` | Standalone syntax analyzer (`"Symbol Table.txt"` -> `Parse Tree.txt`) |
| `epsilon-semantic` | `src/semantic/semantic_main.c` + `epsilon_core` | Standalone semantic analyzer (`<file.epl>` -> `Semantic Output.txt`) |

## Public C Headers (`include/epsilon/`)

- `token.h`: Single source of truth for all 64 `TOKEN_*` enum constants (`EpsilonTokenType`), `epsilon_token_names[]`, and `epsilon_token_from_name()`.
- `parse_tree.h`: Shared fixed-array concrete parse tree (`EpsilonParseTree`, `EpsilonNodeKind`, `EpsilonType`, `epsilon_type_name()`) with semantic decoration slots (`dataType[]`, `symbolIndex[]`).
- `lexer.h`: `epsilon_lex_file(const char *source_path)` and `epsilon_make_symbol_table_path(...)`.
- `parser.h`: `epsilon_parse_file(const char *symbol_table_path)` and `epsilon_get_parse_tree()`.
- `console.h`: `epsilon_console_use_utf8()`, the only place that talks to the operating system's console; each program's `main()` calls it once.
- `interpreter.h`: `epsilon_run_tree(const EpsilonParseTree *tree)`.
- `semantic.h`: `epsilon_analyze_tree(EpsilonParseTree *tree, const char *output_path)`, `epsilon_make_semantic_output_path(...)`, and hardcoded type-table queries (`epsilon_binary_result_type`, `epsilon_unary_result_type`, `epsilon_can_assign`).

### Return Code Convention
All stage entrypoints (`epsilon_lex_file`, `epsilon_parse_file`, `epsilon_analyze_tree`) follow a consistent contract:
- `0` — stage succeeded with zero language errors (warnings allowed in Stage 3); for Stage 4, the program ran to its end.
- `1` — stage completed and reported lexical/syntax/semantic errors (output artifact written); for Stage 4, a runtime error stopped the program (message on stderr).
- `-1` — fatal I/O or invalid-input error (no output artifact written); for Stage 4, the tree is missing or was never analyzed.

Thin standalone wrappers (`lexer_main.c`, `parser_main.c`, `semantic_main.c`) map any non-zero return to exit code `1`.

## Stage 4 (Interpreter)

Implemented in `src/interpreter/interpreter.c` (`include/epsilon/interpreter.h`). It walks the parser's decorated `EpsilonParseTree` (`epsilon_get_parse_tree()`) and runs only when Stage 3 returned `0`; `epsilon run <file.epl>` does lex → parse → semantic → run. It reads `symbolIndex[]` and the declarators' `dataType[]` that Stage 3 left on the tree, and nothing else from earlier stages. Behaviour is fixed by ADR-008 to ADR-011 in [decisions.md](decisions.md); the code is explained step by step in `HOW THE INTERPRETER WORKS.md` (study branch). The `interpreter` suite in `tests/run_tests.py` (cases in `tests/interpreter_cases.py`) is registered with CTest.

## Desktop IDE (`tools/ide/`)

`tools/ide/epsilon_ide.py` is a stdlib-only Tkinter front end that invokes the real `epsilon-lexer` and `epsilon-parser` binaries built in `build/` and includes an optional GDB-powered statement trace viewer (see [trace-mode-design.md](trace-mode-design.md)).
