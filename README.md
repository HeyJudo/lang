# Epsilon Programming Language (`lang`)

Unified repository for the **Epsilon (`.epl`)** programming language toolchain, combining the lexical analyzer, syntax analyzer, semantic analyzer, interpreter, desktop IDE, shared example programs and automated tests.

## Repository Layout

```text
lang/
├── CMakeLists.txt           # C11 build + CTest suites
├── include/epsilon/         # Shared public C headers (token.h, lexer.h, parser.h)
├── src/
│   ├── common/              # Shared token table & helpers
│   ├── lexer/               # Stage 1: Hardcoded DFA lexical analyzer
│   ├── parser/              # Stage 2: Recursive-descent syntax analyzer
│   ├── semantic/            # Stage 3: Hardcoded top-down semantic analyzer
│   ├── interpreter/         # Stage 4: Tree-walking interpreter
│   └── cli/                 # Unified `epsilon` CLI driver
├── examples/                # Shared .epl sample programs
├── tests/                   # Automated regression & IDE trace tests
├── tools/ide/               # Desktop Epsilon IDE (Python/Tkinter + GDB trace mode)
└── docs/                    # Architecture & design documentation
```

## Quick Start

### Prerequisites
- C11 compiler (`gcc`, `clang`, or MSVC)
- CMake 3.16+
- Python 3 (for running tests and the optional desktop IDE)
- GDB with Python support (optional, for IDE F8 Trace Mode on Windows)

### Build

**Linux / macOS:**
```bash
cmake -S . -B build
cmake --build build
```

**Windows (MinGW-w64):**
```powershell
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build
```

This builds four executables inside `build/`:
- `epsilon` — unified CLI
- `epsilon-lexer` — standalone lexical analyzer
- `epsilon-parser` — standalone syntax analyzer
- `epsilon-semantic` — standalone semantic analyzer

## Usage

### Run a Single Stage or the Full Pipeline (`epsilon`)

```bash
# Run lexical analysis only (writes Symbol Table.txt next to the .epl file)
./build/epsilon lex examples/sampleValidProgram.epl

# Run syntax analysis only (writes Parse Tree.txt next to Symbol Table.txt)
./build/epsilon parse "examples/Symbol Table.txt"

# Run semantic analysis (lex -> parse -> analyze; writes Semantic Output.txt)
./build/epsilon analyze examples/sampleValidProgram.epl

# Run full check pipeline (lex -> parse -> analyze)
./build/epsilon check examples/sampleValidProgram.epl

# Check the program and, if it has no errors, run it (reads input from the keyboard)
./build/epsilon run examples/sampleValidProgram.epl
```

### Run Standalone Stage Binaries

```bash
./build/epsilon-lexer examples/sampleValidProgram.epl
./build/epsilon-parser "examples/Symbol Table.txt"
./build/epsilon-semantic examples/sampleValidProgram.epl
```

### Launch the Desktop IDE

```bash
python tools/ide/epsilon_ide.py
```

## Running Tests

Run all test suites:
```bash
ctest --test-dir build --output-on-failure
```

Or run an individual stage's tests:
```bash
ctest --test-dir build -R lexer --output-on-failure
ctest --test-dir build -R parser --output-on-failure
ctest --test-dir build -R semantic --output-on-failure
ctest --test-dir build -R interpreter --output-on-failure
ctest --test-dir build -R cli --output-on-failure
ctest --test-dir build -R ide_trace --output-on-failure
```

## Documentation

- [Architecture](docs/architecture.md)
- [Design decisions (ADR-001 to ADR-012)](docs/decisions.md)
- [Epsilon IDE Trace Mode Design](docs/trace-mode-design.md)
