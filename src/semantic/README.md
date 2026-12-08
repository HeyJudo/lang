# Semantic Analyzer (Stage 3 — Implemented)

Hardcoded, single-pass, top-down **Epsilon Semantic Analyzer** (`src/semantic/semantic.c`) implementing syntax-directed static semantic checking over the parser's retained concrete parse tree (`include/epsilon/parse_tree.h`), grounded in Robert W. Sebesta's *Concepts of Programming Languages* (12th ed.) and the course checking guide (`PPL.pdf` §7.0).

## Implemented Capabilities
- **Flat global Symbol Table (`SymbolEntry symbolTable[]`) & Change Log (`SymbolChange symbolChanges[]`):** Tracks `Name`, `Type`, `Value`, `Line Declared`, `Initialized`, and `Used`, plus a before/after change log for declarations, inputs, assignments, and compound assignments.
- **Hardcoded Type Compatibility Tables:** Explicit `static const` C lookup tables for binary operators (including `/` → `decimal`, `//` & `%`, numeric-only `+`), unary operators (`-`, `not`), assignment widening (`integer → decimal`), scalar compound-assignment narrowing checks, vector element-wise compound broadcast (`+=`, `-=`, `*=`, `/=`, `%=`, `^=`), vector indexing/slicing (`v[i] → decimal`, `v[a:b]` & `v[] → vector`), and statistical built-ins (`mean`, `median`, `mode`, `variance`).
- **1-to-1 Production Coverage:** One explicit `check_*()` function per Chapter 3 EBNF production (including explicit `check_terminator()` no-op).
- **Diagnostics & Recovery:** Statement continuation, `TYPE_ERROR` poison propagation, separate `reportedUndeclared[]` suppression, original-entry retention on double declarations, constant division-by-zero checks, non-blocking use-before-assignment & unused-variable warnings, and line-sorted output to `stdout` and `Semantic Output.txt`.

## Usage
```powershell
# Unified CLI
./build/epsilon analyze examples/sampleValidProgram.epl
./build/epsilon check examples/sampleValidProgram.epl

# Standalone Stage 3 binary
./build/epsilon-semantic examples/sampleValidProgram.epl

# Automated Stage 3 test suite
ctest --test-dir build -R semantic --output-on-failure
```

## Design References
- [Architecture Decisions (`lang/docs/decisions.md`)](../../docs/decisions.md)
- [Sebesta E12 & Course Rubric Research (`lang/docs/research-references.md`)](../../docs/research-references.md)
