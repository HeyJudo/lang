# Epsilon Architecture & Semantic Decisions Log

This document records the locked design decisions for **Stage 3 (Semantic Analyzer)** and **Stage 4 (Interpreter)** (ADR-001 to ADR-007 for Stage 3, ADR-008 to ADR-012 for Stage 4 and the size limits), along with a **Documentation Change Tracker** so every teammate and future session stays aligned across code, [architecture.md](architecture.md), the Chapter 2–3 PDFs, and the Chapter 4–5 outline (`docs/semantic-interpreter-outline.md`).

---

## Locked Decisions

### ADR-001: Parse Tree Hand-Off (Stage 2 → Stage 3 & Stage 4) — Decorated Parse Tree (No Separate AST)
- **Status:** Locked (2026-12-08)
- **Decision:** Keep `Parse Tree.txt` output identical for human review and existing tests, **and** have `src/parser/parser.c` retain the full program's **concrete parse tree** in fixed-size static parallel arrays exposed via a shared header (`include/epsilon/parse_tree.h`), including each node's kind, token type, raw lexeme, source line number, and semantic annotation slots (`nodeType`, `nodeSymbol`). Do **not** construct a separate AST.
- **Why:**
  - Matches the hardcoded, old-school C11 style of `lexer.c` and `parser.c` (no dynamic allocation required).
  - Gives an exact **1-to-1 correspondence** between every Chapter 3 BNF production and every Chapter 4 semantic rule (`PPL.pdf` p. 36 Rubric #1).
  - Directly implements Sebesta Ch. 3 §3.4's *decorated parse tree* (attribute grammar) model and matches `docs/semantic-interpreter-outline.md` §§4.1, 4.2, 5.1.
  - Avoids fragile re-parsing of `Parse Tree.txt` (which collapses single-child chains with `→` and omits line numbers) and is directly reusable by Stage 4 (Tree-Walking Interpreter).
- **Doc Impact:** Explain this in Section 4.1 / 4.2 and Section 5.2; update the early `ast.h` placeholder mention in `lang/docs/architecture.md` and `lang/src/semantic/README.md` to `parse_tree.h`.

### ADR-002: Variable Scope — Flat Global Scope
- **Status:** Locked (2026-12-08)
- **Decision:** Epsilon uses a **single, flat, program-wide (global) scope** stored in one fixed-size symbol table (`SymbolEntry symbolTable[MAX_SYMBOLS]`). Every declared variable is visible anywhere after its declaration (including inside and after `if`/`elif`/`else` and `while` blocks), and re-declaring an existing variable name anywhere in the program is a double-declaration semantic error.
- **Why:**
  - Epsilon has no user-defined functions/subprograms (only top-level scripts with `if`/`while`, like Python's lack of block scoping for `if`/`while`).
  - Matches `G5-SYNTAX-ANALYZER-DOCUMENTATION-1.pdf` (pages 7, 19, 29, 55), which refers to a single symbol table with no block shadowing.
  - Matches `docs/semantic-interpreter-outline.md` §4.3 (`Name | Type | Value | Line Declared | Initialized | Used`, no `Scope` column).
  - Cleanly describable under Sebesta Ch. 5 as static, single-level (program-wide/global) scoping.
- **Doc Impact:** Explicitly state "flat, program-wide (global) scope" in Section 4.2 and Section 4.3 of Chapter 4.

### ADR-003: Vector Operations & Indexing Types
- **Status:** Locked (2026-12-08)
- **Decision:**
  - **Vector literals:** `[e1, e2, ...]` require every element to be numeric (`integer` or `decimal`); empty `[]` is a valid empty `vector`.
  - **Indexing & slicing:**
    - `v[i]`: base `v` must be `vector`, index `i` must be `integer` → result type is **`decimal`** (since vectors can hold mixed `integer`/`decimal` numbers).
    - `v[a:b]`: base `v` must be `vector`, `a` and `b` must be `integer` → result type is **`vector`**.
    - `v[]`: base `v` must be `vector` → result type is **`vector`**.
  - **Augmented assignment on vectors:** All 6 augmented operators (`+=`, `-=`, `*=`, `/=`, `%=`, `^=`) are valid on a `vector` target with a numeric (`integer` or `decimal`) right-hand side, performing **element-wise broadcast** across the vector's elements.
- **Why:**
  - Matches `G5-SYNTAX-ANALYZER-DOCUMENTATION-1.pdf` p. 19 Rule 5 (*"The augmented operators need an integer, decimal, or vector target"*), `parser.c` lines 413–432, and `sampleValidProgram.epl` lines 33 & 49.
  - Consistent with statistical/array languages (R, NumPy) and avoids asymmetric behavior between `+=` and `-=`.
- **Doc Impact:** Update `docs/semantic-interpreter-outline.md` §4.2, §4.4, and §5.4.3 to document vector slicing (`v[a:b]`), full-vector `v[]`, `v[i] -> decimal`, and element-wise augmented vector assignments.

### ADR-004: Division (`/`), Floor Division (`//`), and Modulo (`%`) Types
- **Status:** Locked (2026-12-08)
- **Decision:**
  - **`/` (division):** Always returns **`decimal`** for any numeric pair (`integer / integer`, `integer / decimal`, `decimal / integer`, `decimal / decimal`). Consequently, `x /= e` on a scalar `integer` target is a narrowing type mismatch (`decimal → integer`), while `decimal /= numeric` and `vector /= numeric` are valid.
  - **`//` (floor division):** Returns **`integer`** for `integer // integer`, and **`decimal`** if either operand is `decimal`.
  - **`%` (modulo / remainder):** Returns **`integer`** for `integer % integer`, and **`decimal`** if either operand is `decimal` (using floor-division remainder `a - b * floor(a / b)` so `-5 % 7 = 2` is well-defined).
- **Why:**
  - Matches `G5-SYNTAX-ANALYZER-DOCUMENTATION-1.pdf` p. 25 (`/` returns `decimal`) and keeps all of `sampleValidProgram.epl` (lines 36, 40–41, 46–47) valid without changing any previous component rules.
  - Keeps vector `%=` and `/=` in ADR-003 completely consistent with decimal-normalized vector elements.
  - Aligns with Sebesta 12th ed. Ch. 7 §§7.2, 7.4, 7.7.3, 7.8 (widening vs. narrowing in compound assignment).
- **Doc Impact:** Document exact result types for `/`, `//`, `%` (and floor-division remainder convention for negative operands) in Section 4.2 and Section 5.3.

### ADR-005: String Concatenation — Keep `+` Numeric-Only
- **Status:** Locked (2026-12-08)
- **Decision:** Keep `+` strictly numeric (`integer` / `decimal`). Do **not** overload `+` for strings.
- **Why:**
  - Preserves Chapter 3 p. 19 Rule 5 (*"Character, string, and boolean variables take `=` only"*) with zero contradiction around `+=` on strings.
  - Matches Chapter 3 p. 13 and `sampleValidProgram.epl` line 30, which already use comma-separated `print(...)` for mixed output.
  - Keeps Section 4.5.2's invalid example (`print("Total: " + count)`) cleanly rejected as a Data Type Mismatch.
- **Doc Impact:** Remove the "(Decide whether `+` also joins strings.)" note in Section 4.2 and state explicitly that `+` is numeric-only.

### ADR-006: Use Before Assignment — Non-Blocking Warning
- **Status:** Locked (2026-12-08)
- **Decision:** Reading a declared variable before any initializer, `=`, or `input(...)` has assigned it emits a **non-blocking warning** (`Warning on line N: variable '<name>' used before being assigned a value.`). Warnings do **not** block Stage 4 (Interpreter), which initializes uninitialized declarations to their type defaults (`integer 0`, `decimal 0.0`, `character ' '`, `string ""`, `boolean false`, `vector []`). Compound assignment (`x += e`) counts as a read of `x` followed by a write to `x`.
- **Why:**
  - Zero conflict with Chapter 3 (`G5-SYNTAX-ANALYZER-DOCUMENTATION-1.pdf`) or `PPL.pdf` (optional Rubric #8 diagnostic).
  - Keeps `sampleValidProgram.epl` (which declares `j` without initializer on line 7) accepted with 0 errors. The sample assigns `j` on line 21, so it has no warnings.
  - Aligns with `docs/semantic-interpreter-outline.md` Shared Conventions (warnings do not block interpreter) and §5.3 (default values), and with Sebesta Ch. 5 §5.8 (initialization).
- **Doc Impact:** Confirm warning severity in Section 4.6 and Section 4.8 error/warning catalog.

### ADR-007: Unary Operators & Chained Relational Comparisons
- **Status:** Locked (2026-12-08)
- **Decision:**
  - **Unary Type Table:** Unary `-` accepts `integer → integer` and `decimal → decimal` (rejecting all other types); `not` accepts `boolean → boolean` (rejecting all other types). When no operator appears at `<unary>` (or any expression rule), the node propagates its child's type unchanged.
  - **Chained relational operators:** Because `parser.c` allows repeated `RELOP` in `<rel_expr>` (e.g., `0 <= x <= 100`), Stage 3 checks each adjacent pair (`a relop b`, then `b relop c`) using the relational compatibility table and produces `boolean`.
- **Why:**
  - Fixes the §4.4 pass-through bug and covers every valid `<unary>` and `<rel_expr>` tree produced by `parser.c`.
  - Aligns with Sebesta Ch. 7 §§7.2.1.1 & 7.5.2 and `PPL.pdf` Unit 4 (pp. 17, 19).
- **Doc Impact:** Add explicit Unary Type Table and chained relational rule to Section 4.2 and Section 4.4.

### ADR-008: Interpreter Behaviour — Runtime Errors, `print`, and `input`
- **Status:** Locked (2026-12-09)
- **Decision:**
  - `epsilon run <file.epl>` runs lex → parse → semantic, and executes only when all three succeed. Exit code `0` = ran to the end, `1` = a runtime error or the program has errors; `epsilon_run_tree()` returns `0` / `1` / `-1` (tree not runnable).
  - A **runtime error** prints `Runtime error on line N: <message>` to **stderr**, stops the program at once (output already printed stays), and exits `1`. The runtime errors are: division / floor division / modulo by zero (including a *variable* that is zero, and `x /= 0`-style assignments, element by element for vectors); a vector index outside `0..length-1`; a slice outside `0 <= a <= b <= length`; integer overflow beyond 64 bits (`+ - * // ^`, unary `-`, `+=`, ...); an integer raised to a negative power; a decimal result that is infinite or not a number; `mean/median/mode/variance` of an empty vector; and an `input` that is not a valid value.
  - `print(a, b, ...)` writes its items **one after the other with nothing between them**, then a line break. Integer `12`; decimal with up to 15 significant digits and always a decimal point (`3.0`, `0.5`, `1e+20`); character itself; string without quotes; boolean `true` / `false`; vector `[1.0, 2.5]`.
  - `input(x)` reads **one line** from standard input: `integer` / `decimal` need a valid number (spaces around are allowed), `boolean` needs `true` or `false`, `character` needs exactly one character, `string` takes the whole line. There is no prompt and no re-prompt; end of input is a runtime error.
- **Why:**
  - `PPL` Rubric / Chapter 3 say a bad `input` value is a *run-time* error, not a syntax error (syntax doc §3.4.3), but give no behaviour; the semantic analyzer can only see a *written* literal zero (`x / (2-2)` passes), so the interpreter must catch the rest.
  - The sample writes `print("Count: ", count)` with the space inside the string, which only makes sense when `print` adds no separator.
- **Doc Impact:** New Chapter 5 section on runtime errors, output format and input; see `DOCUMENT REVISIONS.txt` PART 5. *Open to change:* if the group prefers a space between `print` items it is a one-line change in `execOutput()`.

### ADR-009: Interpreter Number Formats and Statistics
- **Status:** Locked (2026-12-09)
- **Decision:** `integer` is a signed 64-bit value, `decimal` a `double`, a vector a list of `double`s (so `[1, 2]` prints as `[1.0, 2.0]`, consistent with `v[i] -> decimal`). `variance` is the **population variance** (average squared distance from the mean, divide by `n`). `median` of an even count is the average of the two middle numbers. `mode` is the most frequent number and, on a tie, the **smallest** of them.
- **Why:** The docs name the four functions and say they return a decimal, but not which variance or tie rule. These are the usual textbook definitions and are deterministic.
- **Doc Impact:** Chapter 5, statistics functions.

### ADR-010: Slice Endpoints and Vector Bounds
- **Status:** Locked (2026-12-09)
- **Decision:** `v[a:b]` is **half open**: positions `a` up to but **not including** `b`, counting from `0`. `v[]` is the whole vector. `v[i]` needs `0 <= i < length`. Negative positions are errors (no counting from the end).
- **Why:** The docs give the syntax (`<index> ::= <expression> [ COLON <expression> ]`) and the types (ADR-003) but not the meaning of the endpoints. Half open is what the sample `weights[0:2]` most plausibly means and matches Python / NumPy (ADR-003 already cites them).
- **Doc Impact:** Chapter 5, vector operations.

### ADR-011: Evaluation Order — Short-Circuit and Chained Comparisons
- **Status:** Locked (2026-12-09)
- **Decision:** `and` / `or` are **short-circuit**: the right side is not evaluated when the left side already decides the answer (so `x not= 0 and 10 / x > 1` is safe). In `if` / `elif` chains only the first true condition's block runs and later conditions are not evaluated. A chain `a <= b <= c` is true when **every neighbouring pair** is true (ADR-007 checked the types) and stops at the first false pair; each operand is evaluated once. A declaration with no value (re)sets the type default each time it runs; because the scope is flat (ADR-002) a variable declared in a branch that never runs is still visible afterwards with its default.
- **Why:** Sebesta Ch. 7 §7.6 (short-circuit evaluation); the docs are silent. It also avoids runtime errors in guarded expressions.
- **Doc Impact:** Chapter 5, expressions.

### ADR-012: Shared Size Limits Enforced Where They Arise
- **Status:** Locked (2026-12-09)
- **Decision:** Every fixed-size table has one documented limit, enforced by the stage that first sees the input, with a clear message (never silent truncation, never a crash):
  - **Lexer** (`include/epsilon/token.h`): token text at most 127 characters (a string literal counts its quotes); identifier at most `EPSILON_IDENT_MAX` = 63; integer literal at most `9223372036854775807`.
  - **Parser:** a statement of more than `MAX_NODES` = 100000 tree nodes (a compound statement counts its body) and nesting deeper than `MAX_NESTING` = 256 are *syntax errors*. The whole program may hold `EPSILON_MAX_TREE_NODES` = 262144 nodes.
  - **Semantic** (`include/epsilon/parse_tree.h`): at most `EPSILON_MAX_SYMBOLS` = 4096 variables (reported once); the change log keeps 20000 entries and says how many more were left out.
  - **Interpreter:** a string variable holds at most 1023 characters; temporary vectors of one statement at most 1048576 numbers.
- **Why:** Review found that a 64-letter name passed the lexer and parser and then failed in Stage 3 with a wrong message ("not declared"); a statement over the node limit was accepted with pieces silently missing; 1500 nested parentheses crashed the parser; integer literals were never range-checked. Stating the limit where the input enters keeps each stage responsible only for its own job.
- **Doc Impact:** Lexer doc §3 error list, Syntax doc §3.5; `DOCUMENT REVISIONS.txt` PART 5A–5C.

---

## Open Decisions (To Lock During Planning)

| ID | Topic | Status | Summary of Options |
|---|---|---|---|
| **ADR-002** | Variable Scope (Global vs. Block Scope) | Locked | Flat program-wide (global) scope in a single symbol table |
| **ADR-003** | Vector Operations (`+=`, `[i]`, `[a:b]`, `[]`) | Locked | `v[i] -> decimal`, `v[a:b]` & `v[] -> vector`; all 6 augmented ops (`+= -= *= /= %= ^=`) on `vector` with numeric RHS work element-wise |
| **ADR-004** | Division `/` & Modulo `%` Types | Locked | `/` always returns `decimal`; `//` & `%` return `integer` for `(int, int)` and `decimal` when either operand is `decimal` |
| **ADR-005** | String Concatenation with `+` | Locked | `+` is strictly numeric (`integer` / `decimal`); strings use comma-separated `print(...)` |
| **ADR-006** | Use Before Assignment | Locked | Non-blocking warning (`Warning on line N: ...`); does not block Stage 4, which applies §5.3 defaults |
| **ADR-007** | Unary Operators & Chained Relational Ops | Locked | `-` (`int->int`, `dec->dec`), `not` (`bool->bool`), pass-through when no op; chained `<rel_expr>` checks each adjacent pair |
| **ADR-008** | Interpreter runtime errors, `print`, `input` | Locked | `Runtime error on line N:` on stderr, stop, exit 1; `print` items joined with nothing; `input` reads one line |
| **ADR-009** | Number formats & statistics | Locked | int64 / double; population variance; median averages the middle two; mode ties -> smallest |
| **ADR-010** | Slice endpoints | Locked | `v[a:b]` half open, 0-based, no negative positions |
| **ADR-011** | Evaluation order | Locked | short-circuit `and`/`or`, first true `elif` only, chained comparisons test every pair |
| **ADR-012** | Shared size limits | Locked | lexer: 63-char names, int64 literals, 127-char tokens; parser: 100000 nodes/statement, 256 nesting |

---

## Documentation Change Tracker

Track every divergence or update needed across project documents as decisions are finalized.

| Date | Target Document | Section | Change Needed | Related ADR |
|---|---|---|---|---|
| 2026-12-08 | `G5-SYNTAX-ANALYZER-DOCUMENTATION-1.pdf` & Ch. 4 doc | Ch. 3 §3.4 / Ch. 4 §4.1 | Note hand-off: declaration/type/boolean-condition checks described in Ch. 3 text are implemented in Stage 3 (Semantic Analyzer), not Stage 2 (`parser.c`). | — |
| 2026-12-08 | `docs/semantic-interpreter-outline.md` | §4.2, §4.4 | Reconcile compound operators on vectors (`Ch. 3 p. 19 Rule 5` allows `vector` target; `sampleValidProgram.epl` line 49 uses `weights += 5`) and vector slicing (`weights[0:2]`) / empty index (`weights[]`). | ADR-003 |
| 2026-12-08 | `docs/semantic-interpreter-outline.md` | §4.1, §4.2, §5.2 | Document that Stage 3 & Stage 4 traverse the parser's in-memory fixed-array parse tree (while `Parse Tree.txt` remains the printed artifact). | ADR-001 |
| 2026-12-08 | `docs/semantic-interpreter-outline.md` | §4.2, §4.3 | Explicitly state that Epsilon uses flat, program-wide (global) scope (Sebesta Ch. 5 static single-level scoping). | ADR-002 |
| 2026-12-08 | `docs/semantic-interpreter-outline.md` | §4.2, §5.3 | Document `/` always returning `decimal`, `//` & `%` returning `integer` for `(int, int)` and `decimal` otherwise, and floor-division `%` sign rule. | ADR-004 |
| 2026-12-08 | `docs/semantic-interpreter-outline.md` | §4.2 | State explicitly that `+` is numeric-only (no string concatenation overload). | ADR-005 |
| 2026-12-08 | `docs/semantic-interpreter-outline.md` | §4.6, §4.8 | Lock "use before assignment" as a non-blocking warning (aligned with §5.3 runtime defaults and `sampleValidProgram.epl` line 7/40). | ADR-006 |
| 2026-12-08 | `docs/semantic-interpreter-outline.md` | §4.2, §4.4 | Add Unary Type Table (`-`, `not`), fix pass-through propagation for expression rules, and document chained `<rel_expr>` pair checking. | ADR-007 |
| 2026-12-08 | `lang/docs/architecture.md` & `lang/src/semantic/README.md` | Stage 3 integration | Replace early `ast.h` placeholder name with `parse_tree.h` (decorated concrete parse tree). | ADR-001 |
| 2026-12-09 | `docs/architecture.md`, Chapter 5 outline, `DOCUMENT REVISIONS.txt` PART 5 | Stage 4 | Describe the interpreter (`src/interpreter/`, `epsilon run`), runtime errors, `print` / `input` formats, statistics definitions, slice meaning. | ADR-008 – ADR-011 |
| 2026-12-09 | Lexer doc §3, Syntax doc §3.5, Chapter 4 | Limits | Document the lexer limits (63-char names, int64 literals, 127-char tokens), parser limits (100000 nodes / 256 nesting), and the "refused assignment is not logged" / "change log full" / "stale report deleted" behaviour. | ADR-012 |
