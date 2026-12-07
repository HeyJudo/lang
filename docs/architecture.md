# Epsilon Language Architecture

Epsilon is organized as a modular C11 toolchain built with CMake. Each compiler/interpreter stage lives in its own module with one-way dependencies so stages can be built, tested, and evolved independently while sharing common definitions.

## Pipeline & Dependency Flow

```text
common (token.h / token.c)
  ▲
lexer (src/lexer/)               ──▶ Symbol Table.txt  (Stage 1 — implemented)
  ▲
parser (src/parser/)             ──▶ Parse Tree.txt    (Stage 2 — implemented)
  ▲
semantic (src/semantic/)         ──▶ Typed AST / checks (Stage 3 — reserved)
  ▲
interpreter (src/interpreter/)   ──▶ Execution          (Stage 4 — reserved)
  ▲
cli (src/cli/main.c)             ──▶ Unified `epsilon` CLI
```

## Targets Built by CMake

| Target | Source(s) | Purpose |
|---|---|---|
| `epsilon_core` (static lib) | `src/common/token.c`, `src/lexer/lexer.c`, `src/parser/parser.c` | Reusable C library shared by every CLI and future stage |
| `epsilon` | `src/cli/main.c` + `epsilon_core` | Unified driver (`lex`, `parse`, `check`, plus reserved `analyze` & `run`) |
| `epsilon-lexer` | `src/lexer/lexer_main.c` + `epsilon_core` | Standalone lexical analyzer (`<file.epl>` -> `Symbol Table.txt`) |
| `epsilon-parser` | `src/parser/parser_main.c` + `epsilon_core` | Standalone syntax analyzer (`"Symbol Table.txt"` -> `Parse Tree.txt`) |

## Public C Headers (`include/epsilon/`)

- `token.h`: Single source of truth for all 64 `TOKEN_*` enum constants (`EpsilonTokenType`), `epsilon_token_names[]`, and `epsilon_token_from_name()`.
- `lexer.h`: `epsilon_lex_file(const char *source_path)` and `epsilon_make_symbol_table_path(...)`.
- `parser.h`: `epsilon_parse_file(const char *symbol_table_path)`.

### Return Code Convention
Both library entrypoints (`epsilon_lex_file`, `epsilon_parse_file`) follow a consistent contract:
- `0` — stage succeeded with zero language errors.
- `1` — stage completed and reported lexical/syntax errors (output artifact written).
- `-1` — fatal I/O or invalid-input error (no output artifact written).

Thin standalone wrappers (`lexer_main.c`, `parser_main.c`) map any non-zero return to exit code `1`.

## How to Add Stage 3 (Semantic Analyzer) and Stage 4 (Interpreter)

1. Introduce a shared AST header (`include/epsilon/ast.h`) populated by `src/parser/` so downstream stages consume structured C data in memory instead of re-parsing `Parse Tree.txt`.
2. Implement Stage 3 under `src/semantic/` (`include/epsilon/semantic.h`) and add it to `epsilon_core` in `CMakeLists.txt`.
3. Implement Stage 4 under `src/interpreter/` (`include/epsilon/interpreter.h`) and add it to `epsilon_core` in `CMakeLists.txt`.
4. Hook both into `src/cli/main.c` (`analyze`, `check`, `run`) and add corresponding test suites to `tests/run_tests.py` + `CTest`.

## Desktop IDE (`tools/ide/`)

`tools/ide/epsilon_ide.py` is a stdlib-only Tkinter front end that invokes the real `epsilon-lexer` and `epsilon-parser` binaries built in `build/` and includes an optional GDB-powered statement trace viewer (see [trace-mode-design.md](trace-mode-design.md)).
