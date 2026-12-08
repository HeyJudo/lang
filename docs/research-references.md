# Epsilon Stage 3 & 4 Research Brief (Sebesta E12 + `PPL.pdf`)

Compiled from:
1. **Robert W. Sebesta**, *Concepts of Programming Languages*, 12th ed. (Pearson, 2019) — `Concepts of Programming Languages - Sebesta - E12.pdf` (*Print* = TOC page; *PDF* = 1-based viewer page).
2. **Course Module (`PPL.pdf`)** — Units 2–5 & Section 7.0 Final Project Checking Guide (*Printed* page / *PDF* page).
3. **Epsilon Project Artifacts** — `G5-SYNTAX-ANALYZER-DOCUMENTATION-1.pdf`, `docs/semantic-interpreter-outline.md`, `lang/docs/decisions.md`, `lang/src/parser/parser.c`, `lang/examples/sampleValidProgram.epl`.

---

## 1. Course Grading Checklist (`PPL.pdf` §7.0)

### Semantic Analyzer (PPL p. 36 / PDF p. 41)
| # | Criterion | Required Evidence / Diagnostics |
|---|---|---|
| 1 | Implementation of Semantic Rules | A semantic rule for **every syntactic rule** |
| 2 | Input Statement | Data Type Mismatch + Variable Not Declared |
| 3 | Output Statement | Data Type Mismatch + Variable Not Declared |
| 4 | Assignment Statement | Data Type Mismatch + Variable Not Declared |
| 5 | Condition Statement | Data Type Mismatch + Variable Not Declared |
| 6 | Iterative Statement | Data Type Mismatch + Variable Not Declared |
| 7 | Declaration Statement | Data Type Mismatch + Variable Not Declared + Double Declaration + **Warning: Variable declared but not used** |
| 8 | Additional Semantic Error(s) | Optional (e.g., division by zero constant, use before assignment, bad statistical function argument) |
| 9 | Error Recovery | Explicit error recovery strategy |
| 10 | Error Messages | Structured error catalog with line numbers |
| 11 | Changes in Symbol Table value | Demonstrate changes in symbol-table values |

### Interpreter & Final Submission (PPL p. 37 / PDF p. 42)
- **Interpreter criteria (7 items):** Implementation of Modules, Input, Output, Assignment, Condition, Iterative, Declaration.
- **Final project deliverables:** Presence of a **GUI** (`tools/ide/epsilon_ide.py`), **ring-bound final document**, and **flash drive** containing all programs, executables, and sample inputs.

---

## 2. Sebesta 12th Ed. Theory Map for Chapter 4 & Chapter 5

### §4.2 Approach & §4.4 Semantic Rules — Static Semantics & Attribute Grammars
- **Sebesta Citations:** Ch. 3, §3.4 *Attribute Grammars* (Print p. 128; §§3.4.1–3.4.4 PDF pp. 235–238; §§3.4.5–3.4.7 & Figs. 3.6–3.8 PDF pp. 238–245); `PPL.pdf` Unit 2 (pp. 11–13 / PDF pp. 16–18).
- **Key Concepts:**
  - **Static semantics:** Legality rules checked before execution that BNF cannot practically express (e.g., declared-before-use, type compatibility).
  - **Attribute grammar:** Extends a CFG with **attributes** (e.g., `actual_type`, `expected_type`), **semantic functions** (compute attribute values), and **predicates** (boolean legality checks).
  - **Synthesized attributes** flow **up** from children to parent (each `check_*()` expression function returns its computed `EpsilonType`).
  - **Inherited attributes** flow **down/across** from parent/siblings (passing declared `data_type` from `<declaration>` into `<declarator>`).
  - Computing attributes over the parse tree is called **decorating the parse tree** (syntax-directed semantic analysis).
- **Professor Defense Line:** *"The parser checks syntactic form. The semantic analyzer walks the retained parse tree top-down, computing synthesized expression types bottom-up and checking predicates against inherited declaration types and the symbol table."*

### §4.3 Symbol Table & Scope — Names, Bindings, Referencing Environments
- **Sebesta Citations:** Ch. 5, §5.4 *The Concept of Binding* (Print p. 203, PDF pp. 351–354, esp. §5.4.2.1 *Static Type Binding*), §5.5 *Scope* (Print p. 211, PDF pp. 363–365 & 369–374), §5.7 *Referencing Environments* (Print p. 223, PDF pp. 379–382), §5.8 *Named Constants / Initialization* (Print p. 224, PDF p. 384), §1.7.1 *Compilation* (PDF pp. 70–71); `PPL.pdf` Unit 3 (pp. 14–16 / PDF pp. 19–21).
- **Key Concepts:**
  - **Explicit declaration & static type binding:** Variable types are bound at compile/analysis time from explicit declarations and never change; values bind/change dynamically at runtime.
  - **Referencing environment (ADR-002):** Under Epsilon's flat, single-level global scope, the referencing environment at any statement is the set of names declared earlier in source order.
  - **Initialization vs. Scope:** Source position determines visibility; execution paths determine whether a variable received a value.

### §§4.2, 4.4, 4.5 Types, Vectors & Operators — Data Types & Coercions
- **Sebesta Citations:**
  - Ch. 6: §6.1–6.3 *Primitive & String Types* (Print pp. 236–242, PDF pp. 397–408), §6.5 *Array Types* (§6.5.2 Indices, §6.5.5 Array Operations, §6.5.7 Slices, Print p. 250, PDF pp. 420–432), §§6.13–6.15 *Type Checking, Strong Typing, Type Equivalence* (Print pp. 286–288, PDF pp. 480–486).
  - Ch. 7: §7.2 *Arithmetic Expressions* (Print p. 302, PDF pp. 505–509), §7.3 *Overloaded Operators* (Print p. 311, PDF pp. 518–519), §7.4 *Type Conversions* (Print p. 313, PDF pp. 521–525), §7.5 *Relational & Boolean* (Print p. 316, PDF pp. 526–528), §7.6 *Short-Circuit Evaluation* (Print p. 318, PDF pp. 530–531), §7.7.3 *Compound Assignment* (PDF p. 533), §7.8 *Mixed-Mode Assignment* (Print p. 324, PDF p. 539).
  - `PPL.pdf` Unit 4 (pp. 17–23 / PDF pp. 22–28).
- **Key Concepts:**
  - **Floating-point note:** Document clearly if Epsilon's `decimal` is backed by IEEE 754 `double` in C (Sebesta §6.2.1.2 *Floating-Point* vs. §6.2.1.4 fixed *Decimal*).
  - **Widening vs. Narrowing coercion:** `integer → decimal` is a **widening** conversion (safe, allowed implicitly in expressions and assignments); `decimal → integer` is **narrowing** (potential loss of precision/range, rejected).
  - **Vectors (ADR-003):** Normalized to homogeneous `decimal` elements at runtime (matching Sebesta §6.5 & `PPL.pdf` Unit 4), supporting indexing (`v[i] → decimal`), slicing (`v[a:b] → vector`), full vector (`v[] → vector`), and element-wise augmented broadcast (`+= -= *= /= %= ^=`).
  - **Compound assignment (`x op= e`):** Checked in two steps: (1) binary compatibility of `x op e`, then (2) assignment compatibility of storing that result back into `x` (so `integer x; x += 0.5` is rejected because `integer + decimal → decimal` cannot narrow back into `integer`).

### §§4.5.4–4.5.5 Control Structures & Stage 4 Operational Semantics
- **Sebesta Citations:** Ch. 8, §8.2 *Selection Statements* (§8.2.1.2 Control Expression, §8.2.2.4 Multiple Selection, Print p. 332, PDF pp. 554 & 566–568), §8.3 *Iterative Statements* (§8.3.2 Logically Controlled Loops, Print p. 343, PDF pp. 577–579); Ch. 3, §3.5.1 *Operational Semantics* (Print p. 134, PDF pp. 247–249); `PPL.pdf` Unit 5 (pp. 24–27 / PDF pp. 29–32).
- **Key Concepts:**
  - `if`, `elif`, and `while` control expressions must strictly evaluate to `boolean`.
  - Both operands of `and`/`or` are **type-checked statically** in Stage 3, while Stage 4 uses **short-circuit evaluation** at runtime.
  - Stage 4 executes only when Stage 3 reports **0 semantic errors** (warnings do not block execution), framing statement execution via **operational semantics** (before/after symbol table state).

---

## 3. Critical Alignment Fixes Caught During Research

1. **Pass-through rules in §4.4:** `<expression>`, `<or_expr>`, `<and_expr>`, `<rel_expr>`, `<add_expr>`, `<mul_expr>`, `<unary>`, `<power>` **propagate** their child's type when no operator at that level is present; they enforce operator-specific types **only when that operator appears**. `<condition>` enforces `boolean`.
2. **Chained relational operators:** `parser.c` allows repeated `RELOP` in `<rel_expr>` (e.g., `a < b < c`); Stage 3 must explicitly define how repeated relational operators are checked (either chained comparison or left-associative boolean result — to specify cleanly in the design).
3. **Bad function call (§4.6):** `parser.c` only constructs `<func_call>` for `mean`, `median`, `mode`, `variance`; therefore the semantic check is **argument must be `vector`** (e.g., `mean(score)` where `score` is `integer`).
4. **Error recovery for undeclared identifiers (§4.7):** Track reported undeclared names in diagnostic state (or allow a later real declaration to replace an error placeholder) so declaring a variable on a later line doesn't trigger a spurious double-declaration error.
5. **Symbol Table value changes (Rubric #11):** Clearly separate compile-time semantic table (showing constant initializers / `<runtime>` for runtime-computed values) and runtime value updates (declaration, assignment, input) so Rubric #11 is cleanly demonstrated.
