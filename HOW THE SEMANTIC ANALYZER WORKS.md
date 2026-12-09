# How the εpsilon Semantic Analyzer Works

A guide to `src/semantic/semantic.c` (the commented copy in this folder).
Read it next to the code: every function named here has a comment block above it.
The type rules come from `docs/decisions.md` (ADR-001 to ADR-007).

---

## 1. The big picture

The lexer cut the program into tokens. The parser checked that the tokens are in
a valid **order** and built a **parse tree**. The semantic analyzer checks the
**meaning**: is every variable declared, do the types fit, is every condition a
true-or-false value.

```
 program.epl ──► LEXER ──► Symbol Table.txt ──► PARSER ──► parse tree (in memory)
                                                                 │
                                                                 ▼
                                                        SEMANTIC ANALYZER
                                                                 │
                                    ┌────────────────────────────┤
                                    ▼                            ▼
                   screen + Semantic Output.txt        verdict: accepted / rejected
        (symbol table, change log, errors, warnings)
```

It only runs when the lexer and the parser found **no errors**, because it needs a
correct tree. It never reads the `.epl` file or the Symbol Table; its only input is
the tree that `epsilon_get_parse_tree()` returns.

Example: `x = "hello" + 5` has a valid shape, so the parser accepts it. The
semantic analyzer rejects it, because `+` cannot join a string and an integer.

---

## 2. What happens when you run it

`epsilon_analyze_tree()` does everything in this order (`semantic_main.c` and the
CLI only call it):

1. **Clears its state** (`resetSemanticState()`) and opens `Semantic Output.txt`.
2. **Walks the tree** from the root, statement by statement (`check_program()`).
3. **Warns about unused variables** (`checkUnusedVariables()`).
4. **Prints the report**: the symbol table, the change log, then the errors (sorted
   by line), the warnings, and the verdict:
   `0 semantic error(s), N warning(s) found. The program is accepted.` or
   `N semantic error(s), M warning(s) found. The program is rejected.`

Errors never stop the walk, so one run finds as many problems as possible.
It returns 0 (accepted), 1 (rejected) or -1 (bad tree, or the output file cannot be
created).

---

## 3. The symbol table

One table for the whole program: a variable declared anywhere is visible everywhere
after it, even after an `if` or `while` block (**flat, global scope**, ADR-002).

| Column | Meaning |
|---|---|
| Name, Type | the variable and its declared type |
| Value | the literal it was given, `<runtime>` if only the running program can know, `<uninitialized>`, or `<error>` |
| DeclLine | the line it was declared on |
| Init | `Yes` once it was given a value (initializer, `=`, or `input`) |
| Used | `Yes` once it was read |

`Init` makes the **"used before being assigned"** warning. `Used` makes the
**"declared but never used"** warning. Declaring the same name twice is an error
("already declared on line N") and the first declaration is kept.

Next to it is the **change log**: one line for every `DECLARE`, `ASSIGN`, `INPUT`
and `COMPOUND` (`+=` and friends), with the value before and after.

---

## 4. How an expression gets its type

Every expression node gets a type, and it is worked out **from the bottom up**: the
types of the small parts decide the type of the bigger part. The checkers call each
other from the loosest rule to the tightest, the same order as the parser's rules:

```
check_expression → check_or_expr → check_and_expr → check_rel_expr
   → check_add_expr → check_mul_expr → check_unary → check_power → check_primary
```

That is why `*` binds tighter than `+`, and `+` tighter than `<`. `check_primary()` is
where the types start: a literal has a known type, a variable's type comes from the
symbol table, `v[i]` and `mean(v)` have their own rules.

### Worked example: `decimal avg = count / 2` (with `integer count`)

| Step | Node | Type |
|---|---|---|
| 1 | `count` (a variable) | integer, from the symbol table (and `count` is marked **used**) |
| 2 | `2` (a literal) | integer |
| 3 | `count / 2` | the table says integer `/` integer = **decimal** |
| 4 | can a decimal go into `avg`, a decimal? | yes → `avg` is added to the symbol table |

---

## 5. The type tables

Every type decision is a lookup in a table written in the source and fixed at compile
time (`binaryResultType`, `unaryResultType`, `canAssignTable`). Nothing is built while
the program runs, and a missing entry simply means "not allowed".

| Operator | Allowed | Result |
|---|---|---|
| `+` `-` `*` `^` | integer / decimal with integer / decimal | decimal if either side is decimal, else integer |
| `/` | integer / decimal with integer / decimal | **always decimal** (ADR-004) |
| `//` `%` | integer / decimal with integer / decimal | integer for two integers, else decimal |
| `<` `<=` `>` `>=` | numbers only | boolean |
| `==` `!=` | numbers with numbers, or the **same** type on both sides | boolean |
| `and` `or` | boolean with boolean | boolean |
| unary `-` | integer, decimal | the same type |
| `not` | boolean | boolean |

- `+` is **numeric only**; strings are never joined with `+` (ADR-005). Use
  `print("Total: ", count)`.
- A chain like `0 <= x <= 100` checks each neighbouring pair (ADR-007).
- **Assignment** accepts the same type, plus integer into decimal (widening).
  Decimal into integer is refused.
- `x += e` is checked as `x + e` and the result must fit back in `x`. So `x /= 2`
  on an integer `x` is an error (the result is a decimal), but on a decimal it is fine.
- `character`, `string` and `boolean` variables take `=` only.
- **Vectors:** every element must be a number (ADR-003); `v[i]` is a decimal; `v[a:b]`
  and `v[]` are vectors; every augmented operator works on a vector with a numeric
  right side (it changes every element); `mean`, `median`, `mode`, `variance` take a
  vector and give a decimal; `input(v)` is refused.

---

## 6. Statement by statement

| Statement | What is checked | Function |
|---|---|---|
| `integer x = e, y` | type word; each name not already declared; initializer checked **before** the name is added, so `integer x = x + 1` finds that `x` does not exist yet; value must fit | `check_declaration()`, `check_declarator()` |
| `x = e`, `x += e` | `x` declared; value fits; compound rules above | `check_assignment()` |
| `input(x)` | `x` declared, not a vector; counts as giving `x` a value | `check_input()` |
| `print(...)` | every name declared (counts as used); every expression valid | `check_output_stmt()` and helpers |
| `if` / `elif` / `while` | the condition is **boolean**; then the block's statements | `check_if()`, `check_while()`, `check_condition()`, `check_block()` |

Each grammar rule of the parser has one matching `check_...` function, in the same
order, so the checker can be read against the grammar.

---

## 7. Errors and warnings

**Errors** (the program is rejected):

| Message | When |
|---|---|
| `variable 'x' is not declared.` | used before any declaration (reported once per name) |
| `variable 'x' is already declared on line N.` | the same name declared twice |
| `cannot initialize T variable 'x' with U.` / `cannot assign U to T variable 'x'.` | the value does not fit the variable |
| `operator '+' cannot be applied to A and B.` | the table has no entry for that pair |
| `unary operator '-' cannot be applied to T.` | `-` on a non-number, `not` on a non-boolean |
| `operator '+=' cannot be applied to string variable 's'.` | augmented operator on a character, string or boolean |
| `condition in 'if' statement must be boolean, got T.` | also for `elif` and `while` |
| `division by zero.` | `/`, `//`, `%`, `/=`, `%=` with a literal zero on the right |
| `vector element must be numeric, got T.` | `[1, "a"]` |
| `vector index must be integer, got T.` | `v[1.5]` |
| `cannot index non-vector variable 'x' of type T.` | `x[0]` on an integer |
| `function 'mean' expects a vector argument, got T.` | |
| `cannot read input into vector variable 'v'.` | |

**Warnings** (the program is still accepted, ADR-006):

| Message | When |
|---|---|
| `variable 'x' used before being assigned a value.` | read while `Init` is still `No` |
| `variable 'x' is declared but never used.` | `Used` is still `No` at the end |

**No chain of errors.** When something is already wrong, the node gets the type
`TYPE_ERROR`. Any later rule that meets `TYPE_ERROR` stays quiet, so one mistake is
reported once.

---

## 8. Worked example

```
integer count = 3
decimal avg = count / 2
print("Average: ", avg)
count = "five"
integer spare
```

```
=== SEMANTIC SYMBOL TABLE ===
Name                 | Type       | Value                          | DeclLine | Init | Used
count                | integer    | "five"                         |        1 | Yes  | Yes
avg                  | decimal    | <runtime>                      |        2 | Yes  | Yes
spare                | integer    | <uninitialized>                |        5 | No   | No

Semantic error on line 4: cannot assign string to integer variable 'count'.
Warning on line 5: variable 'spare' is declared but never used.
1 semantic error(s), 1 warning(s) found. The program is rejected.
```

Line 2 is fine (integer / integer is a decimal). Line 4 is the error: a string cannot go
into an integer. `spare` is never read, so it only earns a warning.

---

## 9. Does it do what the decisions say?

| Rule | Met? | Where to show it |
|---|---|---|
| Flat global scope (ADR-002) | Yes | one `symbolTable[]`; no scope field; a name declared inside an `if` block is a duplicate if declared again after it |
| Vector rules (ADR-003) | Yes | `check_vector_lit()`, `check_index()`, the vector branch of `check_assignment()` |
| `/` is decimal, `//` and `%` follow the operands (ADR-004) | Yes | the `SEM_OP_DIV`, `SEM_OP_FLOORDIV`, `SEM_OP_MOD` rows of `binaryResultType` |
| `+` is numeric only (ADR-005) | Yes | the `SEM_OP_ADD` row has only integer and decimal |
| Use before assignment is a warning (ADR-006) | Yes | `lookupVariableForRead()` and `check_assignment()` call `semanticWarning()`, not `semanticError()` |
| Unary operators and chained comparisons (ADR-007) | Yes | `check_unary()`, `check_rel_expr()` |
| Type rules fixed in the source, nothing dynamic | Yes | the three tables are `static const`; every array has a fixed size; there is no `malloc` in the file |
| Only semantics | Yes | no reading of the source and no token decisions; it only reads the tree |

### Questions the professor might ask, and the answers

- **"Why does the semantic analyzer exist as a separate stage?"** The parser only
  knows the *shape* of the program. Whether a name was declared, or whether two
  types can be added, depends on what is declared earlier, which needs the symbol
  table. Each stage answers one kind of question.
- **"How do you know the type of `a + b * 2`?"** `b * 2` is worked out first (the
  tree puts the tighter operator lower), then `a` and that result are looked up in
  the `+` table.
- **"What is a decorated parse tree?"** The same tree the parser built, plus a type
  (`dataType`) and a symbol-table row (`symbolIndex`) stored for each node.
- **"Why is `integer x = 5 / 2` an error?"** `/` always gives a decimal (ADR-004), and
  a decimal does not fit an integer. `integer x = 5 // 2` is fine.
- **"Why a warning and not an error for use before assignment?"** The interpreter
  gives every variable a default value, so the program still runs (ADR-006).

---

## 10. Limits to know

These are fixed-size choices and edge cases found while reading the code:

- A variable name longer than **63 characters** is stored cut short, so a later use of
  the full name reports "not declared" (a false error). The lexer and parser accept
  any length.
- The parse tree holds **262144 nodes**; a very long program gets
  `parse tree exceeded maximum capacity`. The symbol table holds **4096** variables.
- "Division by zero" only sees a **written** zero (`x / 0`), not `x / (2 - 2)`.
- "Used before being assigned" follows the order of the text, not the order the program
  runs: a variable assigned later inside a loop still warns on an earlier read.
- Integer literals are not range-checked.
- After a failed assignment (`count = "five"`) the change log still shows the new value.

---

## 11. Function map

| Function | Job |
|---|---|
| `epsilon_binary_result_type()`, `epsilon_unary_result_type()`, `epsilon_can_assign()` | the table lookups (public, in `semantic.h`) |
| `sym_lookup()`, `sym_insert()`, `sym_update()`, `sym_mark_used()` | the symbol table |
| `recordSymbolChange()` | add a line to the change log |
| `lookupVariableForRead()`, `reportUndeclaredOnce()` | find a variable that is being read |
| `semanticError()`, `semanticWarning()`, `sortDiagnosticsByLine()` | collect and order the messages |
| `check_expression()` ... `check_primary()` | expression types, loosest to tightest |
| `check_index()`, `check_vector_lit()`, `check_func_call()` | vectors and statistics functions |
| `combineBinary()`, `tokenToBinaryOp()`, `isConstantZero()` | operator helpers |
| `check_declaration()`, `check_declarator()`, `check_data_type()` | declarations |
| `check_assignment()`, `check_assign_op()`, `compoundAssignToBinaryOp()` | assignments |
| `check_input()`, `check_output_stmt()` and its helpers | `input` and `print` |
| `check_if()`, `check_while()`, `check_condition()`, `check_block()` | conditions and blocks |
| `check_statement()`, `check_program()` | the walk |
| `checkUnusedVariables()` | the end-of-program warning pass |
| `printSymbolTable()`, `printSymbolChangeLog()`, `printDiagnosticsAndSummary()` | the report |
| `epsilon_analyze_tree()` | run everything |

---

## 12. Running it

From the repository root (build once, then run):

```
cmake -S . -B build
cmake --build build
./build/epsilon check examples/sampleValidProgram.epl
```

Without CMake:

```
gcc -std=c11 -Wall -Wextra -Iinclude -o epsilon src/common/token.c src/lexer/lexer.c src/parser/parser.c src/semantic/semantic.c src/cli/main.c
./epsilon check examples/sampleValidProgram.epl
```

| Sample | Result |
|---|---|
| `sampleValidProgram.epl` | `0 semantic error(s), 8 warning(s) found. The program is accepted.` |
| `sampleSemanticErrors.epl` | `29 semantic error(s), 2 warning(s) found. The program is rejected.` (one example of every error kind) |
| `sampleSyntaxErrors.epl`, `sampleLexicalErrors.epl` | stop before this stage: the lexer or the parser rejects them first |

`epsilon check` runs the lexer, the parser and the semantic analyzer in order and
writes `Symbol Table.txt`, `Parse Tree.txt` and `Semantic Output.txt` next to the
`.epl` file. `epsilon analyze` does the same.

---

## Added later: changes to the semantic analyzer

- **Refused assignments are not logged.** `count = "five"` reports the error, but the change
  log no longer shows `count` taking the new value (it never did). Same for a refused
  `x /= 2` on an integer. The variable still counts as "given a value", so one mistake does
  not also produce a "used before being assigned" warning.
- **The change log says when it is full.** After 20000 entries it prints
  "(change log full: N further changes are not listed)" instead of stopping silently.
- **Variable limit.** 4096 variables (`EPSILON_MAX_SYMBOLS` in `parse_tree.h`); running out
  is reported once. Names are at most 63 characters (`EPSILON_IDENT_MAX`): the lexer now
  enforces this, so the name stored here always matches the name used later.
- **`Semantic Output.txt` is deleted at the start of a run** (`epsilon_remove_stale_semantic_output`),
  so a run that stops at the lexer or parser leaves no report from an older version.
- **No console code here any more.** `SetConsoleOutputCP` moved to `src/common/console.c`
  and is called by each `main()`.
- **Still display only.** `extractSimpleLiteral()` / `extractValueTag()` only copy a literal's
  text into the report; they never compute a value. Computing values is the interpreter's job
  (`HOW THE INTERPRETER WORKS.md`). Likewise "division by zero" here only sees a zero that is
  *written* in the source; the interpreter raises the error when a variable turns out to be 0.
