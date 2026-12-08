# Epsilon Architecture & Semantic Decisions Log

This document records the locked design decisions for **Stage 3 (Semantic Analyzer)** and **Stage 4 (Interpreter)**, along with a **Documentation Change Tracker** so every teammate and future session stays aligned across code, [architecture.md](architecture.md), the Chapter 2–3 PDFs, and the Chapter 4–5 outline (`docs/semantic-interpreter-outline.md`).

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
  - Keeps `sampleValidProgram.epl` (which declares `j` without initializer on line 7 and reads `j` on line 40 before assigning on line 93) accepted with 0 errors.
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
