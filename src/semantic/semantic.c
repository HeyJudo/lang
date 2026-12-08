#include "epsilon/semantic.h"
#include "epsilon/token.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
__declspec(dllimport) int __stdcall SetConsoleOutputCP(unsigned int codePage);
#endif

#define SEM_MAX_SYMBOLS     1024
#define SEM_NAME_MAX        64
#define SEM_VALUE_MAX       128
#define SEM_MAX_SNAPSHOTS   4096
#define SEM_MAX_UNDECLARED  512
#define SEM_MAX_DIAGNOSTICS 500
#define SEM_MESSAGE_MAX     256

typedef struct {
    char name[SEM_NAME_MAX];
    EpsilonType type;
    char value[SEM_VALUE_MAX];
    int lineDeclared;
    int initialized;
    int used;
} SymbolEntry;

typedef struct {
    int line;
    char action[24];
    char name[SEM_NAME_MAX];
    char typeName[16];
    char beforeValue[SEM_VALUE_MAX];
    char afterValue[SEM_VALUE_MAX];
} SymbolChange;

typedef struct {
    int line;
    char text[SEM_MESSAGE_MAX];
} DiagnosticEntry;

/* ============================================================================
 * Hardcoded Type Compatibility Tables (Sebesta Ch. 6-7, ADRs 003-007)
 * ============================================================================ */

static const EpsilonType binaryResultType[SEM_OP_COUNT][TYPE_COUNT][TYPE_COUNT] = {
    [SEM_OP_ADD] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_INTEGER, [TYPE_DECIMAL] = TYPE_DECIMAL },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_DECIMAL, [TYPE_DECIMAL] = TYPE_DECIMAL }
    },
    [SEM_OP_SUB] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_INTEGER, [TYPE_DECIMAL] = TYPE_DECIMAL },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_DECIMAL, [TYPE_DECIMAL] = TYPE_DECIMAL }
    },
    [SEM_OP_MUL] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_INTEGER, [TYPE_DECIMAL] = TYPE_DECIMAL },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_DECIMAL, [TYPE_DECIMAL] = TYPE_DECIMAL }
    },
    /* ADR-004: '/' always yields decimal for any numeric pair */
    [SEM_OP_DIV] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_DECIMAL, [TYPE_DECIMAL] = TYPE_DECIMAL },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_DECIMAL, [TYPE_DECIMAL] = TYPE_DECIMAL }
    },
    /* ADR-004: '//' and '%' yield integer for (int, int) and decimal otherwise */
    [SEM_OP_FLOORDIV] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_INTEGER, [TYPE_DECIMAL] = TYPE_DECIMAL },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_DECIMAL, [TYPE_DECIMAL] = TYPE_DECIMAL }
    },
    [SEM_OP_MOD] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_INTEGER, [TYPE_DECIMAL] = TYPE_DECIMAL },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_DECIMAL, [TYPE_DECIMAL] = TYPE_DECIMAL }
    },
    [SEM_OP_POW] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_INTEGER, [TYPE_DECIMAL] = TYPE_DECIMAL },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_DECIMAL, [TYPE_DECIMAL] = TYPE_DECIMAL }
    },
    [SEM_OP_LT] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN }
    },
    [SEM_OP_LE] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN }
    },
    [SEM_OP_GT] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN }
    },
    [SEM_OP_GE] = {
        [TYPE_INTEGER] = { [TYPE_INTEGER] = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN },
        [TYPE_DECIMAL] = { [TYPE_INTEGER] = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN }
    },
    [SEM_OP_EQ] = {
        [TYPE_INTEGER]   = { [TYPE_INTEGER]   = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN },
        [TYPE_DECIMAL]   = { [TYPE_INTEGER]   = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN },
        [TYPE_CHARACTER] = { [TYPE_CHARACTER] = TYPE_BOOLEAN },
        [TYPE_STRING]    = { [TYPE_STRING]    = TYPE_BOOLEAN },
        [TYPE_BOOLEAN]   = { [TYPE_BOOLEAN]   = TYPE_BOOLEAN },
        [TYPE_VECTOR]    = { [TYPE_VECTOR]    = TYPE_BOOLEAN }
    },
    [SEM_OP_NEQ] = {
        [TYPE_INTEGER]   = { [TYPE_INTEGER]   = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN },
        [TYPE_DECIMAL]   = { [TYPE_INTEGER]   = TYPE_BOOLEAN, [TYPE_DECIMAL] = TYPE_BOOLEAN },
        [TYPE_CHARACTER] = { [TYPE_CHARACTER] = TYPE_BOOLEAN },
        [TYPE_STRING]    = { [TYPE_STRING]    = TYPE_BOOLEAN },
        [TYPE_BOOLEAN]   = { [TYPE_BOOLEAN]   = TYPE_BOOLEAN },
        [TYPE_VECTOR]    = { [TYPE_VECTOR]    = TYPE_BOOLEAN }
    },
    [SEM_OP_AND] = {
        [TYPE_BOOLEAN] = { [TYPE_BOOLEAN] = TYPE_BOOLEAN }
    },
    [SEM_OP_OR] = {
        [TYPE_BOOLEAN] = { [TYPE_BOOLEAN] = TYPE_BOOLEAN }
    }
};

/* ADR-007: Unary operator compatibility table */
static const EpsilonType unaryResultType[SEM_UNARY_COUNT][TYPE_COUNT] = {
    [SEM_UNARY_NEG] = {
        [TYPE_INTEGER] = TYPE_INTEGER,
        [TYPE_DECIMAL] = TYPE_DECIMAL
    },
    [SEM_UNARY_NOT] = {
        [TYPE_BOOLEAN] = TYPE_BOOLEAN
    }
};

/* Assignment compatibility table: exact match + integer -> decimal widening */
static const int canAssignTable[TYPE_COUNT][TYPE_COUNT] = {
    [TYPE_INTEGER]   = { [TYPE_INTEGER]   = 1 },
    [TYPE_DECIMAL]   = { [TYPE_DECIMAL]   = 1, [TYPE_INTEGER] = 1 },
    [TYPE_CHARACTER] = { [TYPE_CHARACTER] = 1 },
    [TYPE_STRING]    = { [TYPE_STRING]    = 1 },
    [TYPE_BOOLEAN]   = { [TYPE_BOOLEAN]   = 1 },
    [TYPE_VECTOR]    = { [TYPE_VECTOR]    = 1 }
};

EpsilonType epsilon_binary_result_type(SemBinaryOp op, EpsilonType left, EpsilonType right) {
    EpsilonType result;
    if (left == TYPE_ERROR || right == TYPE_ERROR) {
        return TYPE_ERROR;
    }
    if (op < 0 || op >= SEM_OP_COUNT || left < 0 || left >= TYPE_COUNT || right < 0 || right >= TYPE_COUNT) {
        return TYPE_ERROR;
    }
    result = binaryResultType[op][left][right];
    return result == TYPE_NONE ? TYPE_ERROR : result;
}

EpsilonType epsilon_unary_result_type(SemUnaryOp op, EpsilonType operand) {
    EpsilonType result;
    if (operand == TYPE_ERROR) {
        return TYPE_ERROR;
    }
    if (op < 0 || op >= SEM_UNARY_COUNT || operand < 0 || operand >= TYPE_COUNT) {
        return TYPE_ERROR;
    }
    result = unaryResultType[op][operand];
    return result == TYPE_NONE ? TYPE_ERROR : result;
}

int epsilon_can_assign(EpsilonType target, EpsilonType value) {
    if (target == TYPE_ERROR || value == TYPE_ERROR) {
        return 1;
    }
    if (target < 0 || target >= TYPE_COUNT || value < 0 || value >= TYPE_COUNT) {
        return 0;
    }
    return canAssignTable[target][value];
}

/* ============================================================================
 * Static Semantic Analyzer State (Fixed Arrays, Zero malloc)
 * ============================================================================ */

static EpsilonParseTree *currentTree;
static FILE *reportFile;

static SymbolEntry symbolTable[SEM_MAX_SYMBOLS];
static int symbolCount;

static SymbolChange symbolChanges[SEM_MAX_SNAPSHOTS];
static int snapshotCount;

static char reportedUndeclared[SEM_MAX_UNDECLARED][SEM_NAME_MAX];
static int undeclaredCount;

static DiagnosticEntry errors[SEM_MAX_DIAGNOSTICS];
static int errorCount;
static int unlistedErrorCount;

static DiagnosticEntry warnings[SEM_MAX_DIAGNOSTICS];
static int warningCount;
static int unlistedWarningCount;

static void resetSemanticState(void) {
    currentTree = NULL;
    reportFile = NULL;
    symbolCount = 0;
    snapshotCount = 0;
    undeclaredCount = 0;
    reportedUndeclared[0][0] = '\0';
    errorCount = 0;
    unlistedErrorCount = 0;
    warningCount = 0;
    unlistedWarningCount = 0;
}

static void emitOutput(const char *text) {
    fputs(text, stdout);
    if (reportFile != NULL) {
        fputs(text, reportFile);
    }
}

static void semanticError(int line, const char *format, ...) {
    va_list arguments;
    if (errorCount >= SEM_MAX_DIAGNOSTICS) {
        unlistedErrorCount++;
        return;
    }
    errors[errorCount].line = line;
    va_start(arguments, format);
    vsnprintf(errors[errorCount].text, SEM_MESSAGE_MAX, format, arguments);
    va_end(arguments);
    errorCount++;
}

static void semanticWarning(int line, const char *format, ...) {
    va_list arguments;
    if (warningCount >= SEM_MAX_DIAGNOSTICS) {
        unlistedWarningCount++;
        return;
    }
    warnings[warningCount].line = line;
    va_start(arguments, format);
    vsnprintf(warnings[warningCount].text, SEM_MESSAGE_MAX, format, arguments);
    va_end(arguments);
    warningCount++;
}

static void sortDiagnosticsByLine(DiagnosticEntry *list, int count) {
    int i;
    int j;
    DiagnosticEntry key;
    for (i = 1; i < count; i++) {
        key = list[i];
        for (j = i - 1; j >= 0 && list[j].line > key.line; j--) {
            list[j + 1] = list[j];
        }
        list[j + 1] = key;
    }
}

/* ============================================================================
 * Parse Tree Traversal (Stub — Populated in Tasks 3 & 4)
 * ============================================================================ */

static void check_program(int root) {
    (void)root;
}

static void checkUnusedVariables(void) {
    int i;
    for (i = 0; i < symbolCount; i++) {
        if (!symbolTable[i].used) {
            semanticWarning(symbolTable[i].lineDeclared,
                            "variable '%s' is declared but never used.",
                            symbolTable[i].name);
        }
    }
}

/* ============================================================================
 * Report Printer & Public Entrypoints
 * ============================================================================ */

static void printSymbolTable(void) {
    char lineBuf[512];
    int i;

    emitOutput("=== SEMANTIC SYMBOL TABLE ===\n");
    emitOutput("Name                 | Type       | Value                          | Line | Init | Used\n");
    emitOutput("---------------------+------------+--------------------------------+------+------+-----\n");
    if (symbolCount == 0) {
        emitOutput("(empty)\n");
    } else {
        for (i = 0; i < symbolCount; i++) {
            snprintf(lineBuf, sizeof lineBuf,
                     "%-20s | %-10s | %-30.30s | %4d | %-4s | %-4s\n",
                     symbolTable[i].name,
                     epsilon_type_name(symbolTable[i].type),
                     symbolTable[i].value,
                     symbolTable[i].lineDeclared,
                     symbolTable[i].initialized ? "Yes" : "No",
                     symbolTable[i].used ? "Yes" : "No");
            emitOutput(lineBuf);
        }
    }
    emitOutput("\n");
}

static void printSymbolChangeLog(void) {
    char lineBuf[512];
    int i;

    emitOutput("=== SYMBOL TABLE CHANGES ===\n");
    emitOutput("Line | Action   | Variable             | Type       | Before               | After\n");
    emitOutput("-----+----------+----------------------+------------+----------------------+----------------------\n");
    if (snapshotCount == 0) {
        emitOutput("(no changes)\n");
    } else {
        for (i = 0; i < snapshotCount; i++) {
            snprintf(lineBuf, sizeof lineBuf,
                     "%4d | %-8s | %-20s | %-10s | %-20.20s | %.40s\n",
                     symbolChanges[i].line,
                     symbolChanges[i].action,
                     symbolChanges[i].name,
                     symbolChanges[i].typeName,
                     symbolChanges[i].beforeValue,
                     symbolChanges[i].afterValue);
            emitOutput(lineBuf);
        }
    }
    emitOutput("\n");
}

static void printDiagnosticsAndSummary(void) {
    char lineBuf[SEM_MESSAGE_MAX + 64];
    int i;
    int totalErrors = errorCount + unlistedErrorCount;
    int totalWarnings = warningCount + unlistedWarningCount;

    sortDiagnosticsByLine(errors, errorCount);
    sortDiagnosticsByLine(warnings, warningCount);

    for (i = 0; i < errorCount; i++) {
        snprintf(lineBuf, sizeof lineBuf, "Semantic error on line %d: %s\n",
                 errors[i].line, errors[i].text);
        emitOutput(lineBuf);
    }
    if (unlistedErrorCount > 0) {
        snprintf(lineBuf, sizeof lineBuf, "(only the first %d semantic errors are listed)\n",
                 SEM_MAX_DIAGNOSTICS);
        emitOutput(lineBuf);
    }
    for (i = 0; i < warningCount; i++) {
        snprintf(lineBuf, sizeof lineBuf, "Warning on line %d: %s\n",
                 warnings[i].line, warnings[i].text);
        emitOutput(lineBuf);
    }
    if (unlistedWarningCount > 0) {
        snprintf(lineBuf, sizeof lineBuf, "(only the first %d warnings are listed)\n",
                 SEM_MAX_DIAGNOSTICS);
        emitOutput(lineBuf);
    }

    if (totalErrors > 0) {
        snprintf(lineBuf, sizeof lineBuf,
                 "%d semantic error(s), %d warning(s) found. The program is rejected.\n",
                 totalErrors, totalWarnings);
    } else {
        snprintf(lineBuf, sizeof lineBuf,
                 "0 semantic error(s), %d warning(s) found. The program is accepted.\n",
                 totalWarnings);
    }
    emitOutput(lineBuf);
}

int epsilon_make_semantic_output_path(const char *source_path, char *out, size_t out_size) {
    size_t folderLength = 0;
    size_t i;
    int written;

    if (source_path == NULL || out == NULL || out_size == 0) {
        return -1;
    }
    for (i = 0; source_path[i] != '\0'; i++) {
        if (source_path[i] == '/' || source_path[i] == '\\') {
            folderLength = i + 1;
        }
    }
    written = snprintf(out, out_size, "%.*sSemantic Output.txt", (int)folderLength, source_path);
    if (written < 0 || (size_t)written >= out_size) {
        return -1;
    }
    return 0;
}

int epsilon_analyze_tree(EpsilonParseTree *tree, const char *output_path) {
    int totalErrors;

#ifdef _WIN32
    SetConsoleOutputCP(65001);
#endif
    resetSemanticState();

    if (tree == NULL || tree->root < 0 || tree->root >= tree->count) {
        printf("Error: invalid parse tree passed to semantic analyzer.\n");
        return -1;
    }

    if (output_path != NULL) {
        reportFile = fopen(output_path, "w");
        if (reportFile == NULL) {
            printf("Error: cannot create %s.\n", output_path);
            return -1;
        }
    }

    currentTree = tree;

    if (tree->overflow) {
        semanticError(1, "parse tree exceeded maximum capacity (%d nodes); semantic analysis may be incomplete.",
                      EPSILON_MAX_TREE_NODES);
    }

    /* Step 1: Top-down walk over the parse tree */
    check_program(tree->root);

    /* Step 2: End-of-program pass for declared-but-unused warnings */
    checkUnusedVariables();

    /* Step 3: Print Symbol Table, Symbol Change Log, Diagnostics & Verdict */
    printSymbolTable();
    printSymbolChangeLog();
    printDiagnosticsAndSummary();

    if (reportFile != NULL) {
        fclose(reportFile);
        reportFile = NULL;
        printf("Semantic output written to %s.\n", output_path);
    }

    totalErrors = errorCount + unlistedErrorCount;
    return totalErrors > 0 ? 1 : 0;
}
