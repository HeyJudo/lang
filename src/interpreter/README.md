# Interpreter (Stage 4)

`interpreter.c` runs a program that the lexer, parser and semantic analyzer accepted.
It walks the parser's decorated parse tree (`epsilon_get_parse_tree()`) and carries out
each statement: declarations, assignments, `input`, `print`, `if` / `elif` / `else`,
`while`, vector operations and the statistics functions.

- Public API: `include/epsilon/interpreter.h` (`epsilon_run_tree`).
- Entry point: `epsilon run <file.epl>` (`src/cli/main.c`).
- Behaviour decisions: ADR-008 to ADR-011 in `docs/decisions.md` (runtime errors, `print` and
  `input` formats, statistics definitions, slice meaning, evaluation order).
- Tests: the `interpreter` suite in `tests/run_tests.py`; the cases are in
  `tests/interpreter_cases.py`.
- Study guide (study branch): `HOW THE INTERPRETER WORKS.md`.

It only runs the program. Type checking belongs to Stage 3; reading the source belongs to
Stages 1 and 2. It uses `symbolIndex[]` and the declarators' `dataType[]` that Stage 3 left
on the tree.
