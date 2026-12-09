# How the εpsilon Interpreter Works

A guide to `src/interpreter/interpreter.c`. Read it next to the code: every function
named here has a comment block above it. The behaviour rules (what each runtime error
is, how `print` shows things) are ADR-008 to ADR-011 in `docs/decisions.md`.
Read `HOW THE SEMANTIC ANALYZER WORKS.md` first: this file is built the same way.

---

## 1. The big picture

The lexer cut the program into tokens. The parser checked the **order** and built a
parse tree. The semantic analyzer checked the **meaning** (types, declarations). The
interpreter **runs** the program.

```
 program.epl ─► LEXER ─► PARSER ─► SEMANTIC ANALYZER ─► INTERPRETER ─► program output
                           │              │                   ▲
                           └── parse tree ┴─ (decorated) ─────┘
```

It runs only when the three earlier stages found **no errors**. Its only input is the
decorated parse tree from `epsilon_get_parse_tree()`. It never reads the `.epl` file and
never re-checks a type.

What it takes from the tree:

| From | What | Used for |
|---|---|---|
| Parser | `kind[]`, `token[]`, `line[]`, `lexeme[]`, `firstChild[]`, `nextSibling[]` | the shape and the literals |
| Semantic analyzer | `symbolIndex[]` on every identifier node | which variable the name is |
| Semantic analyzer | `dataType[]` on every declarator | the declared type (to make the variable) |

Each stage does only its own job: the interpreter does not decide whether `"a" + 5` is
allowed (Stage 3 did); that program never reaches it.

---

## 2. What happens when you run it

`epsilon run program.epl` (in `src/cli/main.c`):

1. runs lexer → parser → semantic analyzer (the same as `epsilon check`);
2. if any of them reported errors it stops: "The program has errors and was not run.";
3. otherwise prints `--- running program.epl ---` and calls `epsilon_run_tree(tree)`.

`epsilon_run_tree()` then:

1. `releaseVariables()` / `prepareVariables()` — make every variable (see §4);
2. `setjmp(...)` — remember where to come back to if a runtime error happens (§8);
3. for each top-level `<statement>` call `execStatement()`;
4. flush the output, free the vectors, return `0` (ran) or `1` (runtime error).

---

## 3. Values

A **Value** is what an expression produces: a type tag plus the field for that type.

```c
typedef struct {
    EpsilonType type;      /* which of the fields below counts */
    long long i;           /* integer   (64 bit)               */
    double d;              /* decimal                          */
    int b;                 /* boolean                          */
    char c;                /* character                        */
    const char *s; int slen;   /* string: pointer + length     */
    const double *v; int n;    /* vector: pointer + count      */
} Value;
```

A string or a vector Value does **not own** its data; it points at the characters or
numbers that live in a variable, in the parse tree (string literals keep their text in
`lexeme[]`), or in the *arena* (§7). So passing a Value around is cheap and `v[1:3]` is
just `base + 1` with a smaller count (no copying).

Vectors store every element as a `double`. That is why `[1, 2]` prints as `[1.0, 2.0]`
and `v[i]` is always a decimal (ADR-003).

---

## 4. Variables

One flat global scope (ADR-002): a static array `vars[EPSILON_MAX_SYMBOLS]`. The index
is the `symbolIndex` the semantic analyzer put on each identifier node, so looking up a
variable is `vars[T->symbolIndex[identNode]]` — no names, no searching.

Each `Variable` owns its storage: a `char str[1024]` for a string, a `malloc`'d `vec`
for a vector (it grows when needed). `storeValue()` is the **only** function that writes
a variable. It also does the one conversion the language has: an integer stored into a
decimal variable becomes a decimal. For a string or vector it **copies** the data into
the variable's own storage (`memmove`, because `v = v[1:3]` copies from inside `v` itself).

`prepareVariables()` runs before the first statement. It scans the node arrays for every
declarator and creates that variable with its default (integer 0, decimal 0.0, character
`' '`, string `""`, boolean false, vector `[]`; ADR-006). Why before? Because the scope
is flat: a variable declared inside an `if` that never runs is still visible afterwards,
with its default value. (A node is just a number from `0` to `count - 1`, so "find every
declarator" is a plain `for` loop over `kind[]`.)

---

## 5. Expressions: one function per grammar rule

This is the same ladder as in `semantic.c`, but each function returns a **Value** instead
of a type:

```
evalExpression → evalOr → evalAnd → evalRel → evalAdd → evalMul → evalUnary → evalPower → evalPrimary
```

Loosest rule at the top, tightest at the bottom; that is why `*` binds tighter than `+`.

| Function | Rule | What it does |
|---|---|---|
| `evalPrimary` | `<primary>` | a literal, a variable (with optional `[ ]`), `( expr )`, a vector literal, a function call |
| `evalPower` | `primary ^ power` | calls itself on the right: `2 ^ 3 ^ 2 = 2 ^ 9` |
| `evalUnary` | `- x` / `not x` | negate / invert |
| `evalMul`, `evalAdd` | `* / // %`, `+ -` | a loop, left to right: `left = arith(op, left, right)` |
| `evalRel` | `< <= > >= == not=` | a chain `0 <= x <= 100` tests every neighbouring pair (ADR-011) |
| `evalAnd`, `evalOr` | `and`, `or` | **short-circuit**: stop at the first deciding operand |

How an operator is found: the tree stores the operator as a `NODE_TOKEN` child between
its operands, so `evalAdd` walks `first, op, second, op, third ...` with
`child = nextSibling[...]`.

**Arithmetic (`arith`, `intOp`, `decimalOp`)** follows ADR-004:

- `/` always gives a decimal; `+ - * // % ^` give an integer for (integer, integer),
  else a decimal.
- `//` rounds toward minus infinity (`-7 // 2 = -4`); `%` takes the sign of the divisor
  (`-5 % 7 = 2`).
- Integer `+ - *` are **checked**: `intAdd/intSub/intMul` stop with "integer overflow"
  instead of wrapping around. `^` uses repeated squaring with the same checks.
- Every decimal result goes through `decimalChecked()`: infinity or "not a number" is a
  runtime error.

**`evalIndexed`** (ADR-010): `v[i]` → decimal; `v[a:b]` → positions `a` up to but not
including `b`; `v[]` → the whole vector. A position outside the vector is a runtime error.

**`statistic`** (ADR-009): `mean`, `median`, `mode`, `variance`. An empty vector is a
runtime error. `median` and `mode` sort a copy (in the arena).

---

## 6. Statements

`execStatement()` looks at the child of `<statement>` and calls the matching function —
the same dispatch as `check_statement()`:

| Function | What it does |
|---|---|
| `execDeclaration` | for each name: store the initializer, or the type default |
| `execAssignment` | `=` stores; `+=` etc. on a number is `x = x op value`; on a vector it changes **every element** in place (broadcast, ADR-003) |
| `execInput` → `readInputInto` | read one line and convert it to the variable's type |
| `execOutput` | print the items, then a line break |
| `execIf` | walk `IF cond block (ELIF cond block)* (ELSE block)?`; the **first** true condition runs; later conditions are not evaluated |
| `execWhile` | `while (evalCondition) execBlock` |
| `execBlock` | `execStatement` for each statement inside `{ }` — no new scope |

**`print`** has four tree shapes (string only, variable only, string + variable, general
list). All four print their items one after the other with nothing between them, then a
newline. That is why the sample says `print("Count: ", count)` with the space *inside* the
string. Number formats: integer `12`; decimal up to 15 significant digits and always a
point (`3.0`, `0.5`); boolean `true`/`false`; vector `[1.0, 2.5]` (ADR-008/009).

**`input`** reads one line from standard input (no prompt). integer/decimal must be a
valid number; boolean must be `true` or `false`; character must be exactly one
character; string takes the whole line. Anything else is a runtime error.

---

## 7. The arena (temporary vectors)

A vector literal such as `[1, 2, 3]` needs somewhere to live while the statement runs.
The interpreter has one big static array of doubles, the **arena**, used like a stack:

- `arenaAlloc(n)` hands out the next `n` doubles (`arenaTop += n`);
- every `execStatement()` notes `arenaTop` when it starts and puts it back when it ends,
  so the memory is reused and nothing leaks.

Values stored in variables are *copied out* of the arena by `storeValue()` first.

---

## 8. Runtime errors

Some mistakes cannot be seen before the program runs: dividing by a variable that turns
out to be zero, an index past the end, bad input, an integer that no longer fits in 64
bits. `runtimeError(line, ...)`:

1. flushes the program's output so far (so the order on screen is right),
2. prints `Runtime error on line N: <message>` to **stderr**,
3. sets `runFailed` and calls `longjmp` back to the `setjmp` in `epsilon_run_tree()`.

`setjmp`/`longjmp` is C's "jump straight out of many nested calls". It is used here so
that the ~40 evaluation functions do not each have to check a return code after every
call. After the jump `epsilon_run_tree()` frees the vectors and returns `1`.

The list of runtime errors is in ADR-008.

---

## 9. Where to find things

| Question | Look at |
|---|---|
| How is `x += 1` run? | `execAssignment` → `arith` → `intOp` → `storeValue` |
| Where does `/` become a decimal? | `arith` (`tok != TOKEN_DIVIDE` test) |
| Where is "division by zero" raised? | `intOp`, `decimalOp` |
| Where is a string literal's quote removed? | `evalLiteralToken` |
| Why is a never-run declaration still visible? | `prepareVariables` |
| How does `elif` skip the later conditions? | `execIf` (`pending`, `taken`) |
| What stops `and` from evaluating the right side? | `evalAnd` |

---

## 10. Worked example

```
integer count = 7
count += 1
print("Count: ", count)
```

1. `prepareVariables()` sees the declarator `count` (symbolIndex 0, type integer) and
   makes `vars[0]` with value 0.
2. `execDeclaration`: the initializer `7` → `evalExpression` goes down the ladder to
   `evalPrimary` → `evalLiteralToken` → integer 7. `storeValue` puts it in `vars[0]`.
3. `execAssignment` for `count += 1`: `opToken` is `TOKEN_PLUS_ASSIGN`, `rhs` = 1. The
   variable is not a vector, so `arith(TOKEN_PLUS, 7, 1)` → `intOp` → `intAdd` → 8,
   stored with `storeValue`.
4. `execOutput`: the shape is *string + variable* (`NODE_MIXED_OUTPUT`). It prints the
   string without quotes (`Count: `), then the variable (`8`), then `\n`:
   `Count: 8`.

---

## 11. Try it

```
epsilon run examples/sampleValidProgram.epl
```

The sample reads six values with `input` (three at the top, then three in the last loop); give them on standard input:

```
printf '7\nMaria\n3\n1\n2\n3\n' | epsilon run examples/sampleValidProgram.epl
```

Tests: `python tests/run_tests.py --suite interpreter --build-dir build`. The cases are in
`tests/interpreter_cases.py`: one tuple per program (source, input, expected output, exit
code, expected error text). Adding a case is the quickest way to learn what a rule does.
