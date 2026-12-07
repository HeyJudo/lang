# Epsilon IDE: Trace mode (design)

Date: 2026-11-26. Status: approved by the user (2026-11-26), with a Play button added.

## Why
The user will explain the Epsilon parser to a professor who checks the code line by line.
Trace mode is visual support for that explanation: pick one statement, then step through
the **real parser** as it reads that statement from the symbol table, decides where it ends,
and builds its parse tree. At every step the screen shows the C function that is running,
with the current line highlighted, and the live values of the parser's variables.

## Goals
- Trace **one statement**, picked by putting the cursor on it in the editor.
- Step forward and back, one function call at a time, with the presenter in control.
- Each step **highlights**, at the same time:
  - the current line in `εpsilonSyntaxAnalyzer.c` (strong highlight), with the whole current function lightly shaded;
  - the current token in the `.epl` editor;
  - the current token in the collected-statement strip;
  - the newest node in the growing parse tree;
  - any variable whose value changed since the last step.
- It is optional. The normal IDE stays as it is.

## Non-goals
- Lexer tracing (DFA states). This is a possible phase 2 using the same method. Not in this build.
- Tracing a whole program in one go: it takes about 20 s, which is too slow to wait for during a talk.
- Editing code inside the trace window.

## Anti-goals (a failure even if it works)
- Changing either `.c` file, or showing logic that is not the graded code. No reimplementation in Python.
- Values that are approximate or reconstructed: every value shown must be read from the running program.

## Constraints
- Needs `gcc` and `gdb` on PATH. This laptop has WinLibs gcc 16.2 and gdb 18.1 with Python.
  When they are missing, the Trace button explains why, and the rest of the IDE is unaffected.
- gcc linking needs the short-path `-B` workaround, because the Windows username has a space.
- Single file, stdlib only, in `epsilon_ide.py`. The gdb helper script ships as a string inside it.
- Must also work from `Epsilon IDE.exe`. Rebuild it with `build_exe.bat` after the change.

## Approaches considered
| | Approach | Trade-off | Decision |
|---|---|---|---|
| A | Compile a debug copy of the **unchanged** C file (`-g -O0`) and run it under gdb. Breakpoints record every function call with its C line and variable values. | Exact and real, no code changes. Needs gcc/gdb on the presenting PC. | **Picked by the user** |
| B | Add trace `printf`s into the C source | No debugger needed, but adds clutter to the graded code | Rejected |
| C | Re-implement the parser in Python for the animation | Shows code that is not graded | Rejected |

Measured with A: full sample program = 1,531 stops in about 21 s (too slow). One statement = about 2 s (fine).

## How it works
1. **Start.** With the cursor on a line of the `.epl`, click **Trace** (toolbar, F8). The IDE saves the file,
   runs the real lexer (so the symbol table is fresh), then compiles a debug parser if needed.
   The debug parser is cached in `%LOCALAPPDATA%\EpsilonIDE\` and rebuilt when the `.c` file changes.
2. **Find the statement (pass 1).** gdb runs the parser with a breakpoint on `collectStatement`.
   After each collect, it reads `statementLine[0..statementLength-1]`. The first statement whose
   lines include the cursor line is statement *k*. If no statement covers that line (for example
   a blank line or a comment), the next statement after it is used.
3. **Record (pass 2).** Run again, skip *k-1* collects using gdb's ignore count, then stop at:
   - `collectStatement` entry and each of its `return` lines (this shows **why the statement ended**);
   - `addToStatement` (each token read from the symbol table into the statement buffer);
   - every `parse_*` function, plus `matchToken`, `syntaxError`, `recoverFromError`.
   Stop recording when `collectStatement` is entered for statement *k+1*.
   The `return` line numbers are found by scanning the C source inside `collectStatement`,
   not hard-coded.
4. **At each stop, record:**
   - the function name, C line, and call stack (function names);
   - globals: `tokenType` (as its name), `lexeme`, `tokenLine`, `statementPosition`, `statementLength`,
     `groupDepth`, `panicMode`, `errorCount`, `readType`/`readLexeme`;
   - the frame's arguments (for example `parent`);
   - the statement buffer (types, lexemes, lines);
   - the current tree: `nodeCount`, labels and child/sibling links, read in bulk with `read_memory`.
   Output is one JSON object per line, in a temp file. The IDE loads it once, and then stepping is instant.

## The trace window (separate window, can be maximized for a projector)
```
┌ Trace · line 6 · statement 2 ───────────────────────────────────────────────┐
│ ◀ Back   Next ▶   Step 14 / 96   ◀◀ Prev statement   Next statement ▶▶        │
├─ program.epl ───────────────────────┬─ Now running ──────────────────────────┤
│  6 │ integer [count] = 0            │ parse_declarator(parent=2)   C line 963│
├─ εpsilonSyntaxAnalyzer.c ───────────┤ tokenType  IDENT     ← changed         │
│ 962 │ static void parse_declarator( │ lexeme     'count'   ← changed         │
│▶963 │     int node = addNode(...    │ groupDepth 0   panicMode 0  errors 0   │
│ 964 │     ...                       │ Call stack: parse_statement            │
│     │                               │   └ parse_declaration                  │
│     │                               │      └ parse_declarator                │
│     │                               ├─ Statement tokens ─────────────────────┤
│     │                               │ [integer] [count] [=] [0] [\n]         │
│     │                               │            ▲ statementPosition         │
│     │                               ├─ Parse tree (growing) ─────────────────┤
│     │                               │ <statement> → <declaration>            │
│     │                               │ ├── <data_type> → KW_INTEGER 'integer' │
│     │                               │ └── <declarator>   ◀ new               │
└─────┴───────────────────────────────┴────────────────────────────────────────┘
```
- **▶ Play** steps automatically (Slow / Normal / Fast); manual stepping stays the default.
- Keys: → = next, ← = back, Space = play/pause, Home/End = first/last step, Esc = close.
- "Prev/Next statement" records the neighbouring statement (about 2 s each).
- Same visual language as the IDE: light neutrals, a single blue accent, a yellow highlight for "current/changed".

## Calls made by Claude (the user can override)
- One statement at a time, not the whole program (speed).
- Lexer tracing deferred to phase 2.
- Separate trace window rather than a mode inside the main window (more room, easier to present).
- Current `.epl` token located by its line, plus the k-th occurrence of its lexeme on that line.
  The parser keeps line numbers but no columns. If not found, the whole line is highlighted.
- Every function call is its own step (true tracing), including the long expression chain.

## Left to the builder
- Exact sizes of panes and fonts, and the gdb script structure.
- Handling the gdb `libstdcxx` gdbinit warning (run gdb with `-nx`).
