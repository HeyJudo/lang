/*
 * εpsilon SEMANTIC ANALYZER (semantic.c) - study copy with explanations.
 *
 * WHAT IT DOES IN ONE SENTENCE:
 *   It walks the parse tree the parser built and checks the MEANING of the
 *   program: are variables declared, do the types fit, are conditions boolean.
 *
 * WHERE IT FITS:
 *   Stage 3. The lexer gave tokens, the parser checked their order and built
 *   a tree. This stage only starts when both found no errors. It never reads
 *   the .epl file or the Symbol Table; it only reads the tree
 *   (epsilon_get_parse_tree() in parser.c).
 *
 * THE IDEA (a walk down the tree, then an answer):
 *   1. Go through the statements in order, top to bottom.
 *   2. A declaration puts a variable in the symbol table (name, type,
 *      line, initialized, used).
 *   3. Every expression gets a TYPE, worked out from the types of its parts
 *      ("synthesized attributes": the answer climbs from the leaves up).
 *   4. Every type decision is a lookup in a FIXED table written in the source
 *      (binaryResultType, unaryResultType, canAssignTable). Nothing is
 *      built while the program runs.
 *   5. At the end: warn about variables that were never used, then print the
 *      symbol table, the change log, all errors and warnings, and a verdict.
 *
 * Errors make the program rejected. Warnings do not (decisions ADR-006).
 * Everything uses fixed-size arrays: no malloc anywhere in this file.
 */
#include "epsilon/semantic.h"
#include "epsilon/token.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/*
 * Fixed sizes. Every table in this file has a size written in the source:
 *   SEM_MAX_SYMBOLS    most variables a program may declare
 *   SEM_NAME_MAX       longest variable name kept in the symbol table
 *                      (63 characters + the end-of-string character)
 *   SEM_VALUE_MAX      room for the "value" text shown in the report
 *   SEM_MAX_SNAPSHOTS  most entries in the symbol change log
 *   SEM_MAX_UNDECLARED most different undeclared names remembered
 *   SEM_MAX_DIAGNOSTICS most errors (and most warnings) listed; more are
 *                      still counted but not listed
 *   SEM_MESSAGE_MAX    longest message
 */
#define SEM_MAX_SYMBOLS     EPSILON_MAX_SYMBOLS
#define SEM_NAME_MAX        (EPSILON_IDENT_MAX + 1)
#define SEM_VALUE_MAX       128
#define SEM_MAX_SNAPSHOTS   20000
#define SEM_MAX_UNDECLARED  512
#define SEM_MAX_DIAGNOSTICS 500
#define SEM_MESSAGE_MAX     256

/*
 * ONE ROW OF THE SYMBOL TABLE: one declared variable.
 *   initialized  1 once it was given a value (initializer, =, or input)
 *   used         1 once it was read somewhere (print, expression, +=, ...)
 * "initialized" is what makes the "used before being assigned" warning;
 * "used" is what makes the "declared but never used" warning.
 */
typedef struct {
    char name[SEM_NAME_MAX];
    EpsilonType type;
    char value[SEM_VALUE_MAX];
    int lineDeclared;
    int initialized;
    int used;
} SymbolEntry;

/* ONE LINE OF THE CHANGE LOG: what happened to a variable (DECLARE, ASSIGN,
 * INPUT, COMPOUND), on which line, and its value before and after. The value
 * is only known when the source has a plain literal; otherwise "<runtime>". */
typedef struct {
    int line;
    char action[24];
    char name[SEM_NAME_MAX];
    char typeName[16];
    char beforeValue[SEM_VALUE_MAX];
    char afterValue[SEM_VALUE_MAX];
} SymbolChange;

/* ONE ERROR OR WARNING: the line it belongs to and its message. */
typedef struct {
    int line;
    char text[SEM_MESSAGE_MAX];
} DiagnosticEntry;

/* ============================================================================
 * Hardcoded Type Compatibility Tables (Sebesta Ch. 6-7, ADRs 003-007)
 * ============================================================================ */

/*
 * BINARY OPERATOR TABLE: binaryResultType[operator][left type][right type]
 * is the type of the result. An empty cell (TYPE_NONE) means "this
 * combination is not allowed". Read one row as a small table, for example
 * for SEM_OP_ADD:
 *               right integer   right decimal
 *   left integer    integer        decimal
 *   left decimal    decimal        decimal
 * and every other pair (string + integer, boolean + boolean, ...) is empty,
 * so it is an error. This is the answer to "the type rules must be fixed
 * in the source": they are just this constant table.
 * Rows worth remembering:
 *   - + - * ^         numbers only; decimal wins over integer.
 *   - /               always decimal (ADR-004).
 *   - // and %        integer for (integer, integer), decimal otherwise.
 *   - < <= > >=       numbers only, result boolean.
 *   - == !=           numbers with numbers, or the SAME type on both sides
 *                     (character, string, boolean, vector), result boolean.
 *   - and or          boolean only.
 */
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

/* Unary table: unaryResultType[operator][operand type]. Same idea as above,
 * with one operand. */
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

/*
 * epsilon_binary_result_type(): look up the table above. Returns the result
 * type, or TYPE_ERROR when the pair is not allowed. If either side is
 * already TYPE_ERROR the answer is TYPE_ERROR with NO new message, so one
 * mistake is reported once and does not cause a chain of errors.
 */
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

/* epsilon_unary_result_type(): the same lookup for - and not. */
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

/*
 * epsilon_can_assign(): may a value of type "value" be stored in a variable
 * of type "target"? Same type is always fine; the only extra rule is that an
 * integer may go into a decimal (widening). Decimal into integer is a
 * narrowing and is refused. An error type is accepted silently (the real
 * error was already reported).
 */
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

/*
 * THE STATE OF ONE RUN. These are file-level variables so every function can
 * use them without passing them around. resetSemanticState() clears them at
 * the start of each run.
 *   currentTree         the parse tree being checked
 *   reportFile          Semantic Output.txt (or NULL when not writing it)
 *   symbolTable         the variables found so far, in declaration order
 *   symbolChanges       the change log
 *   reportedUndeclared  names already reported as "not declared", so each
 *                       name is reported once only
 *   errors / warnings   everything found, printed sorted by line at the end
 */
static EpsilonParseTree *currentTree;
static FILE *reportFile;

static SymbolEntry symbolTable[SEM_MAX_SYMBOLS];
static int symbolCount;
static int symbolTableFullReported;   /* the "table is full" error is given once */

static SymbolChange symbolChanges[SEM_MAX_SNAPSHOTS];
static int snapshotCount;
static int unlistedChangeCount;   /* changes that did not fit in symbolChanges */

static char reportedUndeclared[SEM_MAX_UNDECLARED][SEM_NAME_MAX];
static int undeclaredCount;

static DiagnosticEntry errors[SEM_MAX_DIAGNOSTICS];
static int errorCount;
static int unlistedErrorCount;

static DiagnosticEntry warnings[SEM_MAX_DIAGNOSTICS];
static int warningCount;
static int unlistedWarningCount;

/* resetSemanticState(): empty every table and counter before a new run. */
static void resetSemanticState(void) {
    currentTree = NULL;
    reportFile = NULL;
    symbolCount = 0;
    symbolTableFullReported = 0;
    snapshotCount = 0;
    unlistedChangeCount = 0;
    undeclaredCount = 0;
    reportedUndeclared[0][0] = '\0';
    errorCount = 0;
    unlistedErrorCount = 0;
    warningCount = 0;
    unlistedWarningCount = 0;
}

/* emitOutput(): print one piece of the report to the screen AND to
 * Semantic Output.txt, so both always show the same thing. */
static void emitOutput(const char *text) {
    fputs(text, stdout);
    if (reportFile != NULL) {
        fputs(text, reportFile);
    }
}

/*
 * semanticError(): record one error (printf-style message). Errors are not
 * printed now; they are kept and printed in line order at the end. After
 * SEM_MAX_DIAGNOSTICS errors the rest are only counted.
 */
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

/* semanticWarning(): same as semanticError() but for warnings. A warning
 * never makes the program rejected. */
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

/* sortDiagnosticsByLine(): insertion sort by line number. It keeps the
 * original order for the same line, so messages on one line stay in the order
 * they were found. */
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
 * Symbol Table Lookup & Undeclared Tracking Helpers
 * ============================================================================ */

/* sym_lookup(): find a variable by name in the symbol table. Returns its row
 * number, or -1 when it is not declared. */
static int sym_lookup(const char *name) {
    int i;
    for (i = 0; i < symbolCount; i++) {
        if (strcmp(symbolTable[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

/* sym_mark_used(): remember that this variable was read (for the
 * "declared but never used" warning). */
static void sym_mark_used(int idx) {
    if (idx >= 0 && idx < symbolCount) {
        symbolTable[idx].used = 1;
    }
}

/* is_undeclared_reported(): was this name already reported as not declared? */
static int is_undeclared_reported(const char *name) {
    int i;
    for (i = 0; i < undeclaredCount; i++) {
        if (strcmp(reportedUndeclared[i], name) == 0) {
            return 1;
        }
    }
    return 0;
}

/* mark_undeclared_reported(): remember that this name was reported. */
static void mark_undeclared_reported(const char *name) {
    if (undeclaredCount >= SEM_MAX_UNDECLARED || is_undeclared_reported(name)) {
        return;
    }
    snprintf(reportedUndeclared[undeclaredCount], SEM_NAME_MAX, "%s", name);
    undeclaredCount++;
}

/* reportUndeclaredOnce(): "variable 'x' is not declared." - but only the
 * first time that name is seen, so using it ten times gives one error. */
static void reportUndeclaredOnce(int line, const char *name) {
    if (!is_undeclared_reported(name)) {
        semanticError(line, "variable '%s' is not declared.", name);
        mark_undeclared_reported(name);
    }
}

/*
 * lookupVariableForRead(): the tree has an identifier that is being READ
 * (in an expression, a print, ...). Find it in the symbol table.
 *   - Not found: report it once and give the node TYPE_ERROR.
 *   - Found but never given a value: WARNING (not an error, ADR-006).
 *   - Found: mark it used and copy its type onto the node.
 * Returns the symbol row, or -1.
 */
static int lookupVariableForRead(int identNode) {
    const char *name = currentTree->lexeme[identNode];
    int line = currentTree->line[identNode];
    int idx = sym_lookup(name);

    if (idx < 0) {
        reportUndeclaredOnce(line, name);
        currentTree->dataType[identNode] = TYPE_ERROR;
        currentTree->symbolIndex[identNode] = -1;
        return -1;
    }

    /* ADR-006: non-blocking warning when read before being assigned */
    if (!symbolTable[idx].initialized) {
        semanticWarning(line, "variable '%s' used before being assigned a value.", name);
    }
    sym_mark_used(idx);
    currentTree->dataType[identNode] = symbolTable[idx].type;
    currentTree->symbolIndex[identNode] = idx;
    return idx;
}

/* ============================================================================
 * Expression Type Checking (Sebesta Ch. 3 §3.4 Synthesized Attributes)
 * ============================================================================ */

/* check_expression() is used by the functions below before it is defined,
 * so it is declared here first. */
static EpsilonType check_expression(int node);

/* tokenToBinaryOp(): turn an operator token (PLUS, STAR, KW_AND, ...) into
 * its row number in binaryResultType. */
static SemBinaryOp tokenToBinaryOp(int token) {
    switch (token) {
    case TOKEN_PLUS:                  return SEM_OP_ADD;
    case TOKEN_MINUS:                 return SEM_OP_SUB;
    case TOKEN_MULTIPLY:              return SEM_OP_MUL;
    case TOKEN_DIVIDE:                return SEM_OP_DIV;
    case TOKEN_FLOOR_DIVIDE:          return SEM_OP_FLOORDIV;
    case TOKEN_MODULO:                return SEM_OP_MOD;
    case TOKEN_EXPONENT:              return SEM_OP_POW;
    case TOKEN_LESS_THAN:             return SEM_OP_LT;
    case TOKEN_LESS_THAN_OR_EQUAL:    return SEM_OP_LE;
    case TOKEN_GREATER_THAN:          return SEM_OP_GT;
    case TOKEN_GREATER_THAN_OR_EQUAL: return SEM_OP_GE;
    case TOKEN_EQUAL:                 return SEM_OP_EQ;
    case TOKEN_NOT_EQUAL:             return SEM_OP_NEQ;
    case TOKEN_KEYWORD_AND:           return SEM_OP_AND;
    case TOKEN_KEYWORD_OR:            return SEM_OP_OR;
    default:                          return SEM_OP_COUNT;
    }
}

/*
 * combineBinary(): the type of "left op right". Looks the pair up in the
 * table; if it is not allowed, reports "operator '+' cannot be applied to
 * string and integer." and returns TYPE_ERROR. If a side is already an error
 * it stays quiet.
 */
static EpsilonType combineBinary(int opNode, EpsilonType left, EpsilonType right) {
    SemBinaryOp op = tokenToBinaryOp(currentTree->token[opNode]);
    EpsilonType result;

    if (left == TYPE_ERROR || right == TYPE_ERROR) {
        return TYPE_ERROR;
    }
    result = epsilon_binary_result_type(op, left, right);
    if (result == TYPE_ERROR) {
        semanticError(currentTree->line[opNode],
                      "operator '%s' cannot be applied to %s and %s.",
                      currentTree->lexeme[opNode],
                      epsilon_type_name(left),
                      epsilon_type_name(right));
    }
    return result;
}

/*
 * isConstantZero(): is this expression visibly the number zero (0, 0.0,
 * -0, (0))? Used for "division by zero". It only recognises a zero written in
 * the source; it cannot know that 2 - 2 is zero. It walks down through
 * wrapper nodes that have only one child until it reaches a token.
 */
static int isConstantZero(int node) {
    int first;
    int next;
    const char *text;
    int i;
    int hasDigit;

    while (node >= 0) {
        int kind = currentTree->kind[node];
        if (kind == NODE_TOKEN) {
            int tok = currentTree->token[node];
            if (tok == TOKEN_INTEGER_LITERAL) {
                text = currentTree->lexeme[node];
                if (text[0] == '\0') {
                    return 0;
                }
                for (i = 0; text[i] != '\0'; i++) {
                    if (text[i] != '0') {
                        return 0;
                    }
                }
                return 1;
            }
            if (tok == TOKEN_DECIMAL_LITERAL) {
                text = currentTree->lexeme[node];
                hasDigit = 0;
                for (i = 0; text[i] != '\0'; i++) {
                    if (text[i] == '0') {
                        hasDigit = 1;
                    } else if (text[i] != '.') {
                        return 0;
                    }
                }
                return hasDigit;
            }
            return 0;
        }

        first = currentTree->firstChild[node];
        if (first < 0) {
            return 0;
        }
        next = currentTree->nextSibling[first];

        /* Single-child pass-through wrapper (e.g. <expression> -> <or_expr> -> ...) */
        if (next < 0) {
            node = first;
            continue;
        }
        /* Unary minus applied to a constant zero: -0 or -0.0 */
        if (kind == NODE_UNARY && currentTree->kind[first] == NODE_TOKEN
            && currentTree->token[first] == TOKEN_MINUS) {
            node = next;
            continue;
        }
        /* Parenthesized constant zero: (0) or (0.0) */
        if (kind == NODE_PRIMARY && currentTree->kind[first] == NODE_TOKEN
            && currentTree->token[first] == TOKEN_LEFT_PARENTHESIS
            && currentTree->kind[next] == NODE_EXPRESSION) {
            node = next;
            continue;
        }
        return 0;
    }
    return 0;
}

/*
 * check_vector_lit():  [e1, e2, ...]  (grammar rule <vector_lit>).
 * Every element must be an integer or a decimal (ADR-003). The result is
 * always a vector, even when an element is wrong, so one bad element does not
 * hide the rest of the statement.
 */
static EpsilonType check_vector_lit(int node) {
    int child;
    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_EXPRESSION) {
            EpsilonType elemType = check_expression(child);
            if (elemType != TYPE_INTEGER && elemType != TYPE_DECIMAL && elemType != TYPE_ERROR) {
                semanticError(currentTree->line[child],
                              "vector element must be numeric, got %s.",
                              epsilon_type_name(elemType));
            }
        }
    }
    currentTree->dataType[node] = TYPE_VECTOR;
    return TYPE_VECTOR;
}

/*
 * check_func_call():  mean(...), median(...), mode(...), variance(...)
 * (rule <func_call>). The argument must be a vector. The result is a decimal.
 */
static EpsilonType check_func_call(int node) {
    int fnNode = currentTree->firstChild[node];
    int child;
    int argNode = -1;
    EpsilonType argType;

    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_EXPRESSION) {
            argNode = child;
            break;
        }
    }
    if (fnNode < 0 || argNode < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    argType = check_expression(argNode);
    if (argType == TYPE_ERROR) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }
    if (argType != TYPE_VECTOR) {
        semanticError(currentTree->line[fnNode],
                      "function '%s' expects a vector argument, got %s.",
                      currentTree->lexeme[fnNode],
                      epsilon_type_name(argType));
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    currentTree->dataType[node] = TYPE_DECIMAL;
    return TYPE_DECIMAL;
}

/*
 * check_index(): the part inside [ ] after a variable (rule <index>).
 *   v[i]    i must be an integer       -> decimal (ADR-003)
 *   v[a:b]  a and b must be integers   -> vector
 * The variable itself must be a vector. The index expressions are always
 * checked first so a mistake inside them is still found even when the
 * variable is the wrong type.
 */
static EpsilonType check_index(int indexNode, EpsilonType baseType, const char *varName, int baseLine) {
    int child;
    int hasColon = 0;
    int indexError = 0;
    EpsilonType result;

    /* Always check index/slice expressions first so inner errors are still caught */
    for (child = currentTree->firstChild[indexNode]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_EXPRESSION) {
            EpsilonType idxType = check_expression(child);
            if (idxType == TYPE_ERROR) {
                indexError = 1;
            } else if (idxType != TYPE_INTEGER) {
                semanticError(currentTree->line[child],
                              "vector index must be integer, got %s.",
                              epsilon_type_name(idxType));
                indexError = 1;
            }
        } else if (currentTree->kind[child] == NODE_TOKEN && currentTree->token[child] == TOKEN_COLON) {
            hasColon = 1;
        }
    }

    if (baseType == TYPE_ERROR) {
        currentTree->dataType[indexNode] = TYPE_ERROR;
        return TYPE_ERROR;
    }
    if (baseType != TYPE_VECTOR) {
        semanticError(baseLine,
                      "cannot index non-vector variable '%s' of type %s.",
                      varName,
                      epsilon_type_name(baseType));
        currentTree->dataType[indexNode] = TYPE_ERROR;
        return TYPE_ERROR;
    }
    if (indexError) {
        currentTree->dataType[indexNode] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    /* ADR-003: v[a:b] -> vector, v[i] -> decimal */
    result = hasColon ? TYPE_VECTOR : TYPE_DECIMAL;
    currentTree->dataType[indexNode] = result;
    return result;
}

/*
 * check_primary(): the smallest expressions (rule <primary>): a literal
 * (the type is known from the token), a variable (its type comes from the
 * symbol table), v[ ] with an index, a vector literal, a function call, or an
 * expression in ( ). Returns the type and also stores it on the node.
 */
static EpsilonType check_primary(int node) {
    int first = currentTree->firstChild[node];
    EpsilonType result = TYPE_ERROR;

    if (first < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    if (currentTree->kind[first] == NODE_VECTOR_LIT) {
        result = check_vector_lit(first);
    } else if (currentTree->kind[first] == NODE_FUNC_CALL) {
        result = check_func_call(first);
    } else if (currentTree->kind[first] == NODE_TOKEN) {
        int tok = currentTree->token[first];
        switch (tok) {
        case TOKEN_INTEGER_LITERAL:
            result = TYPE_INTEGER;
            currentTree->dataType[first] = result;
            break;
        case TOKEN_DECIMAL_LITERAL:
            result = TYPE_DECIMAL;
            currentTree->dataType[first] = result;
            break;
        case TOKEN_CHARACTER_LITERAL:
            result = TYPE_CHARACTER;
            currentTree->dataType[first] = result;
            break;
        case TOKEN_STRING_LITERAL:
            result = TYPE_STRING;
            currentTree->dataType[first] = result;
            break;
        case TOKEN_KEYWORD_TRUE:
        case TOKEN_KEYWORD_FALSE:
            result = TYPE_BOOLEAN;
            currentTree->dataType[first] = result;
            break;
        case TOKEN_LEFT_PARENTHESIS: {
            int exprNode = currentTree->nextSibling[first];
            if (exprNode >= 0 && currentTree->kind[exprNode] == NODE_EXPRESSION) {
                result = check_expression(exprNode);
            }
            break;
        }
        case TOKEN_IDENTIFIER: {
            int idx = lookupVariableForRead(first);
            EpsilonType baseType = (idx >= 0) ? symbolTable[idx].type : TYPE_ERROR;
            int afterIdent = currentTree->nextSibling[first];

            if (afterIdent >= 0 && currentTree->kind[afterIdent] == NODE_TOKEN
                && currentTree->token[afterIdent] == TOKEN_LEFT_BRACKET) {
                int insideBracket = currentTree->nextSibling[afterIdent];
                if (insideBracket >= 0 && currentTree->kind[insideBracket] == NODE_INDEX) {
                    result = check_index(insideBracket, baseType,
                                         currentTree->lexeme[first],
                                         currentTree->line[first]);
                } else {
                    /* ADR-003: empty brackets v[] -> full vector */
                    if (baseType == TYPE_ERROR) {
                        result = TYPE_ERROR;
                    } else if (baseType != TYPE_VECTOR) {
                        semanticError(currentTree->line[first],
                                      "cannot index non-vector variable '%s' of type %s.",
                                      currentTree->lexeme[first],
                                      epsilon_type_name(baseType));
                        result = TYPE_ERROR;
                    } else {
                        result = TYPE_VECTOR;
                    }
                }
            } else {
                result = baseType;
            }
            currentTree->symbolIndex[node] = idx;
            break;
        }
        default:
            result = TYPE_ERROR;
            break;
        }
    }

    currentTree->dataType[node] = result;
    return result;
}

/* check_power():  primary ^ power  (rule <power>). It nests to the right, so
 * 2 ^ 3 ^ 2 is 2 ^ (3 ^ 2). */
static EpsilonType check_power(int node) {
    int first = currentTree->firstChild[node];
    int opNode;
    int rightNode;
    EpsilonType left;
    EpsilonType right;
    EpsilonType result;

    if (first < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    left = check_primary(first);
    opNode = currentTree->nextSibling[first];
    if (opNode < 0) {
        currentTree->dataType[node] = left;
        return left;
    }

    rightNode = currentTree->nextSibling[opNode];
    if (rightNode < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    right = check_power(rightNode);
    result = combineBinary(opNode, left, right);
    currentTree->dataType[node] = result;
    return result;
}

/* check_unary(): "- x" or "not x" (rule <unary>), or just a <power> when there
 * is no operator. - needs a number, not needs a boolean (ADR-007). */
static EpsilonType check_unary(int node) {
    int first = currentTree->firstChild[node];
    EpsilonType result = TYPE_ERROR;

    if (first < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    if (currentTree->kind[first] == NODE_TOKEN) {
        int tok = currentTree->token[first];
        int operandNode = currentTree->nextSibling[first];
        SemUnaryOp uop = (tok == TOKEN_MINUS) ? SEM_UNARY_NEG : SEM_UNARY_NOT;
        EpsilonType operandType = (operandNode >= 0) ? check_unary(operandNode) : TYPE_ERROR;

        if (operandType == TYPE_ERROR) {
            result = TYPE_ERROR;
        } else {
            result = epsilon_unary_result_type(uop, operandType);
            if (result == TYPE_ERROR) {
                semanticError(currentTree->line[first],
                              "unary operator '%s' cannot be applied to %s.",
                              currentTree->lexeme[first],
                              epsilon_type_name(operandType));
            }
        }
    } else {
        result = check_power(first);
    }

    currentTree->dataType[node] = result;
    return result;
}

/*
 * check_mul_expr():  unary (( * | / | // | % ) unary)*  (rule <mul_expr>).
 * The type is built left to right, one operator at a time. Also reports
 * "division by zero." when the right side of / // % is a literal zero.
 */
static EpsilonType check_mul_expr(int node) {
    int child = currentTree->firstChild[node];
    EpsilonType left;

    if (child < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    left = check_unary(child);
    child = currentTree->nextSibling[child];
    while (child >= 0) {
        int opNode = child;
        int rightNode = currentTree->nextSibling[opNode];
        int opTok = currentTree->token[opNode];
        EpsilonType right;
        EpsilonType res;

        if (rightNode < 0) {
            left = TYPE_ERROR;
            break;
        }
        right = check_unary(rightNode);
        res = combineBinary(opNode, left, right);
        if ((opTok == TOKEN_DIVIDE || opTok == TOKEN_FLOOR_DIVIDE || opTok == TOKEN_MODULO)
            && res != TYPE_ERROR && isConstantZero(rightNode)) {
            semanticError(currentTree->line[opNode], "division by zero.");
            res = TYPE_ERROR;
        }
        left = res;
        child = currentTree->nextSibling[rightNode];
    }

    currentTree->dataType[node] = left;
    return left;
}

/* check_add_expr():  mul_expr (( + | - ) mul_expr)*  (rule <add_expr>). */
static EpsilonType check_add_expr(int node) {
    int child = currentTree->firstChild[node];
    EpsilonType left;

    if (child < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    left = check_mul_expr(child);
    child = currentTree->nextSibling[child];
    while (child >= 0) {
        int opNode = child;
        int rightNode = currentTree->nextSibling[opNode];
        EpsilonType right;

        if (rightNode < 0) {
            left = TYPE_ERROR;
            break;
        }
        right = check_mul_expr(rightNode);
        left = combineBinary(opNode, left, right);
        child = currentTree->nextSibling[rightNode];
    }

    currentTree->dataType[node] = left;
    return left;
}

/*
 * check_rel_expr():  add_expr (relop add_expr)*  (rule <rel_expr>).
 * A chain such as  0 <= x <= 100  is allowed: each NEIGHBOURING pair is
 * checked with the table (0 <= x, then x <= 100) and the answer is boolean
 * (ADR-007).
 */
static EpsilonType check_rel_expr(int node) {
    int child = currentTree->firstChild[node];
    EpsilonType prevType;
    int hasRelop = 0;
    int hadError;

    if (child < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    prevType = check_add_expr(child);
    hadError = (prevType == TYPE_ERROR);
    child = currentTree->nextSibling[child];

    /* ADR-007: check each adjacent pair for chained relational comparisons */
    while (child >= 0) {
        int opNode = child;
        int rightNode = currentTree->nextSibling[opNode];
        EpsilonType rightType;
        EpsilonType pairRes;

        hasRelop = 1;
        if (rightNode < 0) {
            hadError = 1;
            break;
        }
        rightType = check_add_expr(rightNode);
        pairRes = combineBinary(opNode, prevType, rightType);
        if (pairRes == TYPE_ERROR) {
            hadError = 1;
        }
        prevType = rightType;
        child = currentTree->nextSibling[rightNode];
    }

    if (!hasRelop) {
        currentTree->dataType[node] = prevType;
        return prevType;
    }

    currentTree->dataType[node] = hadError ? TYPE_ERROR : TYPE_BOOLEAN;
    return currentTree->dataType[node];
}

/* check_and_expr():  rel_expr (and rel_expr)*  (rule <and_expr>). Both sides
 * must be boolean. */
static EpsilonType check_and_expr(int node) {
    int child = currentTree->firstChild[node];
    EpsilonType left;

    if (child < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    left = check_rel_expr(child);
    child = currentTree->nextSibling[child];
    while (child >= 0) {
        int opNode = child;
        int rightNode = currentTree->nextSibling[opNode];
        EpsilonType right;

        if (rightNode < 0) {
            left = TYPE_ERROR;
            break;
        }
        right = check_rel_expr(rightNode);
        left = combineBinary(opNode, left, right);
        child = currentTree->nextSibling[rightNode];
    }

    currentTree->dataType[node] = left;
    return left;
}

/* check_or_expr():  and_expr (or and_expr)*  (rule <or_expr>). Both sides
 * must be boolean. */
static EpsilonType check_or_expr(int node) {
    int child = currentTree->firstChild[node];
    EpsilonType left;

    if (child < 0) {
        currentTree->dataType[node] = TYPE_ERROR;
        return TYPE_ERROR;
    }

    left = check_and_expr(child);
    child = currentTree->nextSibling[child];
    while (child >= 0) {
        int opNode = child;
        int rightNode = currentTree->nextSibling[opNode];
        EpsilonType right;

        if (rightNode < 0) {
            left = TYPE_ERROR;
            break;
        }
        right = check_and_expr(rightNode);
        left = combineBinary(opNode, left, right);
        child = currentTree->nextSibling[rightNode];
    }

    currentTree->dataType[node] = left;
    return left;
}

/*
 * check_expression(): the top of every expression (rule <expression>). The
 * rules call each other from the loosest to the tightest:
 *   expression -> or_expr -> and_expr -> rel_expr -> add_expr -> mul_expr
 *              -> unary -> power -> primary
 * which is why * binds tighter than +, and + tighter than <, and so on.
 * The type that comes back is stored on the node ("decorating" the tree).
 */
static EpsilonType check_expression(int node) {
    int child = currentTree->firstChild[node];
    EpsilonType result = (child >= 0) ? check_or_expr(child) : TYPE_ERROR;
    currentTree->dataType[node] = result;
    return result;
}

/* check_condition(): the condition after if / elif / while (rule
 * <condition>) must be boolean. "kw" is the word used in the message. */
static void check_condition(int node, const char *kw) {
    int exprNode = currentTree->firstChild[node];
    EpsilonType condType = (exprNode >= 0) ? check_expression(exprNode) : TYPE_ERROR;

    currentTree->dataType[node] = condType;
    if (condType != TYPE_BOOLEAN && condType != TYPE_ERROR) {
        semanticError(currentTree->line[node],
                      "condition in '%s' statement must be boolean, got %s.",
                      kw,
                      epsilon_type_name(condType));
    }
}

/* ============================================================================
 * Symbol Table Write, Change Log & Static Literal Tag Helpers
 * ============================================================================ */

/* recordSymbolChange(): add one line to the change log. After SEM_MAX_SNAPSHOTS
 * lines it only counts the rest; the report says how many were left out. */
static void recordSymbolChange(int line, const char *action, const char *name,
                               EpsilonType type, const char *beforeVal, const char *afterVal) {
    SymbolChange *sc;
    if (snapshotCount >= SEM_MAX_SNAPSHOTS) {
        unlistedChangeCount++;
        return;
    }
    sc = &symbolChanges[snapshotCount++];
    sc->line = line;
    snprintf(sc->action, sizeof sc->action, "%s", action);
    snprintf(sc->name, sizeof sc->name, "%s", name);
    snprintf(sc->typeName, sizeof sc->typeName, "%s", epsilon_type_name(type));
    snprintf(sc->beforeValue, sizeof sc->beforeValue, "%s", beforeVal);
    snprintf(sc->afterValue, sizeof sc->afterValue, "%s", afterVal);
}

/*
 * sym_insert(): add a new variable to the symbol table (a DECLARE change).
 * Returns its row number, or -1 (with an error) when the table is full.
 */
static int sym_insert(const char *name, EpsilonType type, int line,
                      int initialized, const char *initialValue) {
    int idx;
    if (symbolCount >= SEM_MAX_SYMBOLS) {
        /* Say it once; every further variable would only repeat the message. */
        if (!symbolTableFullReported) {
            symbolTableFullReported = 1;
            semanticError(line, "symbol table capacity exceeded (%d variables); "
                                "later declarations are not checked.", SEM_MAX_SYMBOLS);
        }
        return -1;
    }
    idx = symbolCount++;
    snprintf(symbolTable[idx].name, SEM_NAME_MAX, "%s", name);
    symbolTable[idx].type = type;
    snprintf(symbolTable[idx].value, SEM_VALUE_MAX, "%s", initialValue);
    symbolTable[idx].lineDeclared = line;
    symbolTable[idx].initialized = initialized;
    symbolTable[idx].used = 0;

    recordSymbolChange(line, "DECLARE", name, type, "<none>", initialValue);
    return idx;
}

/* sym_update(): a variable was given a value (ASSIGN, INPUT, COMPOUND).
 * Marks it initialized and records the before/after in the change log. */
static void sym_update(int idx, int line, const char *action, const char *newValue) {
    char before[SEM_VALUE_MAX];
    if (idx < 0 || idx >= symbolCount) {
        return;
    }
    snprintf(before, sizeof before, "%s", symbolTable[idx].value);
    symbolTable[idx].initialized = 1;
    snprintf(symbolTable[idx].value, SEM_VALUE_MAX, "%s", newValue);
    recordSymbolChange(line, action, symbolTable[idx].name, symbolTable[idx].type, before, newValue);
}

/*
 * extractSimpleLiteral(): if an expression is just a literal (5, -2.5, "hi",
 * true, [1, 2]) copy its text to out and return 1. Anything that needs the
 * program to RUN to know the value (x + 1) returns 0. Only used to show a
 * value in the report.
 */
static int extractSimpleLiteral(int node, char *out, size_t outSize) {
    int first;
    int next;
    int kind;

    while (node >= 0) {
        kind = currentTree->kind[node];
        if (kind == NODE_TOKEN) {
            int tok = currentTree->token[node];
            if (tok == TOKEN_INTEGER_LITERAL || tok == TOKEN_DECIMAL_LITERAL
                || tok == TOKEN_CHARACTER_LITERAL || tok == TOKEN_STRING_LITERAL
                || tok == TOKEN_KEYWORD_TRUE || tok == TOKEN_KEYWORD_FALSE) {
                snprintf(out, outSize, "%s", currentTree->lexeme[node]);
                return 1;
            }
            return 0;
        }
        if (kind == NODE_VECTOR_LIT) {
            char elemBuf[64];
            size_t pos = 0;
            int child;
            int firstElem = 1;

            out[pos++] = '[';
            for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
                if (currentTree->kind[child] == NODE_EXPRESSION) {
                    if (!extractSimpleLiteral(child, elemBuf, sizeof elemBuf)) {
                        return 0;
                    }
                    if (!firstElem && pos + 2 < outSize) {
                        out[pos++] = ',';
                        out[pos++] = ' ';
                    }
                    firstElem = 0;
                    pos += (size_t)snprintf(out + pos, (pos < outSize) ? outSize - pos : 0, "%s", elemBuf);
                    if (pos >= outSize - 2) {
                        pos = outSize - 2;
                        break;
                    }
                }
            }
            if (pos < outSize - 1) {
                out[pos++] = ']';
            }
            out[pos] = '\0';
            return 1;
        }

        first = currentTree->firstChild[node];
        if (first < 0) {
            return 0;
        }
        next = currentTree->nextSibling[first];
        if (next < 0) {
            node = first;
            continue;
        }
        if (kind == NODE_UNARY && currentTree->kind[first] == NODE_TOKEN
            && currentTree->token[first] == TOKEN_MINUS) {
            char inner[SEM_VALUE_MAX];
            if (extractSimpleLiteral(next, inner, sizeof inner)) {
                snprintf(out, outSize, "-%s", inner);
                return 1;
            }
            return 0;
        }
        if (kind == NODE_PRIMARY && currentTree->kind[first] == NODE_TOKEN
            && currentTree->token[first] == TOKEN_LEFT_PARENTHESIS
            && currentTree->kind[next] == NODE_EXPRESSION) {
            node = next;
            continue;
        }
        return 0;
    }
    return 0;
}

/* extractValueTag(): the text shown as the variable's value in the report: the
 * literal itself, "<runtime>" when it cannot be known now, or "<error>". */
static void extractValueTag(int exprNode, EpsilonType exprType, char *out, size_t outSize) {
    if (exprType == TYPE_ERROR) {
        snprintf(out, outSize, "<error>");
        return;
    }
    if (!extractSimpleLiteral(exprNode, out, outSize)) {
        snprintf(out, outSize, "<runtime>");
    }
}

/* ============================================================================
 * Statement Checkers (1-to-1 with Chapter 3 Productions — Rubric #1)
 * ============================================================================ */

/* check_statement() calls the checkers below, and the checkers for if/while
 * call it back (a block holds statements), so it is declared first. */
static void check_statement(int node);

/* check_terminator(): the end-of-line mark has no meaning to check. It is a
 * function only so every grammar rule has a matching function. */
static void check_terminator(int node) {
    /* Explicit no-op: line terminators carry no semantic action (Rubric #1). */
    (void)node;
}

/* check_data_type(): read the type word (integer, decimal, character, string,
 * boolean, vector) and return it as a type. Rule <data_type>. */
static EpsilonType check_data_type(int node) {
    int tokNode = currentTree->firstChild[node];
    EpsilonType type = TYPE_ERROR;

    if (tokNode >= 0 && currentTree->kind[tokNode] == NODE_TOKEN) {
        switch (currentTree->token[tokNode]) {
        case TOKEN_KEYWORD_INTEGER:   type = TYPE_INTEGER;   break;
        case TOKEN_KEYWORD_DECIMAL:   type = TYPE_DECIMAL;   break;
        case TOKEN_KEYWORD_CHARACTER: type = TYPE_CHARACTER; break;
        case TOKEN_KEYWORD_STRING:    type = TYPE_STRING;    break;
        case TOKEN_KEYWORD_BOOLEAN:   type = TYPE_BOOLEAN;   break;
        case TOKEN_KEYWORD_VECTOR:    type = TYPE_VECTOR;    break;
        default:                      type = TYPE_ERROR;     break;
        }
        currentTree->dataType[tokNode] = type;
    }
    currentTree->dataType[node] = type;
    return type;
}

/*
 * check_declarator():  name  or  name = expression  (rule <declarator>).
 *   - Already declared: error "already declared on line N" (one flat scope,
 *     ADR-002). The first declaration is kept.
 *   - With an initializer: check the expression BEFORE adding the variable,
 *     so  integer x = x + 1  finds that x does not exist yet. The value must
 *     fit the declared type.
 *   - Then add the variable to the symbol table.
 */
static void check_declarator(int node, EpsilonType declType) {
    int identNode = -1;
    int initExpr = -1;
    int child;
    int existing;
    int idx;
    const char *name;
    int line;

    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_TOKEN && currentTree->token[child] == TOKEN_IDENTIFIER && identNode < 0) {
            identNode = child;
        } else if (currentTree->kind[child] == NODE_EXPRESSION) {
            initExpr = child;
        }
    }
    if (identNode < 0) {
        return;
    }

    name = currentTree->lexeme[identNode];
    line = currentTree->line[identNode];
    existing = sym_lookup(name);

    if (existing >= 0) {
        /* Rubric #7 & #9: report double declaration, keep original entry */
        semanticError(line, "variable '%s' is already declared on line %d.",
                      name, symbolTable[existing].lineDeclared);
        if (initExpr >= 0) {
            (void)check_expression(initExpr);
        }
        currentTree->dataType[identNode] = symbolTable[existing].type;
        currentTree->symbolIndex[identNode] = existing;
        currentTree->dataType[node] = symbolTable[existing].type;
        currentTree->symbolIndex[node] = existing;
        return;
    }

    if (initExpr >= 0) {
        char valTag[SEM_VALUE_MAX];
        /* Evaluate initializer BEFORE inserting so "integer x = x + 1" catches undeclared x */
        EpsilonType initType = check_expression(initExpr);
        if (!epsilon_can_assign(declType, initType)) {
            semanticError(line, "cannot initialize %s variable '%s' with %s.",
                          epsilon_type_name(declType), name, epsilon_type_name(initType));
        }
        extractValueTag(initExpr, initType, valTag, sizeof valTag);
        idx = sym_insert(name, declType, line, 1, valTag);
    } else {
        idx = sym_insert(name, declType, line, 0, "<uninitialized>");
    }

    currentTree->dataType[identNode] = declType;
    currentTree->symbolIndex[identNode] = idx;
    currentTree->dataType[node] = declType;
    currentTree->symbolIndex[node] = idx;
}

/* check_declaration():  type declarator (, declarator)*  (rule <declaration>).
 * One type word, then each name is added by check_declarator(). */
static void check_declaration(int node) {
    int child;
    EpsilonType declType = TYPE_ERROR;

    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_DATA_TYPE) {
            declType = check_data_type(child);
        } else if (currentTree->kind[child] == NODE_DECLARATOR) {
            check_declarator(child, declType);
        } else if (currentTree->kind[child] == NODE_TERMINATOR) {
            check_terminator(child);
        }
    }
    currentTree->dataType[node] = declType;
}

/*
 * check_input():  input(x)  (rule <input_stmt>). x must be declared and must
 * not be a vector. A successful input counts as giving x a value.
 */
static void check_input(int node) {
    int child;
    int identNode = -1;

    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_TOKEN && currentTree->token[child] == TOKEN_IDENTIFIER) {
            identNode = child;
        } else if (currentTree->kind[child] == NODE_TERMINATOR) {
            check_terminator(child);
        }
    }
    if (identNode < 0) {
        return;
    }

    {
        const char *name = currentTree->lexeme[identNode];
        int line = currentTree->line[identNode];
        int idx = sym_lookup(name);

        if (idx < 0) {
            reportUndeclaredOnce(line, name);
            currentTree->dataType[identNode] = TYPE_ERROR;
            currentTree->symbolIndex[identNode] = -1;
            return;
        }
        if (symbolTable[idx].type == TYPE_VECTOR) {
            semanticError(line, "cannot read input into vector variable '%s'.", name);
            currentTree->dataType[identNode] = TYPE_ERROR;
            currentTree->symbolIndex[identNode] = idx;
            return;
        }
        sym_update(idx, line, "INPUT", "<input>");
        currentTree->dataType[identNode] = symbolTable[idx].type;
        currentTree->symbolIndex[identNode] = idx;
    }
}

/* check_string_output():  print("text")  - nothing to check, it is a string. */
static void check_string_output(int node) {
    int tokNode = currentTree->firstChild[node];
    if (tokNode >= 0) {
        currentTree->dataType[tokNode] = TYPE_STRING;
    }
    currentTree->dataType[node] = TYPE_STRING;
}

/* check_variable_output():  print(x)  - x must be declared; it counts as
 * "used". */
static void check_variable_output(int node) {
    int identNode = currentTree->firstChild[node];
    if (identNode >= 0) {
        int idx = lookupVariableForRead(identNode);
        currentTree->dataType[node] = (idx >= 0) ? symbolTable[idx].type : TYPE_ERROR;
        currentTree->symbolIndex[node] = idx;
    }
}

/* check_mixed_output():  print("text", x)  - checks each name in the list. */
static void check_mixed_output(int node) {
    int child;
    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_TOKEN && currentTree->token[child] == TOKEN_STRING_LITERAL) {
            currentTree->dataType[child] = TYPE_STRING;
        } else if (currentTree->kind[child] == NODE_TOKEN && currentTree->token[child] == TOKEN_IDENTIFIER) {
            (void)lookupVariableForRead(child);
        }
    }
}

/* check_output_list():  print(expression, expression, ...)  - checks every
 * expression. */
static void check_output_list(int node) {
    int child;
    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_EXPRESSION) {
            (void)check_expression(child);
        }
    }
}

/* check_output_content(): print can hold four shapes; pick the right checker
 * for the one the parser built. */
static void check_output_content(int node) {
    int child = currentTree->firstChild[node];
    if (child < 0) {
        return;
    }
    switch (currentTree->kind[child]) {
    case NODE_STRING_OUTPUT:   check_string_output(child);   break;
    case NODE_VARIABLE_OUTPUT: check_variable_output(child); break;
    case NODE_MIXED_OUTPUT:    check_mixed_output(child);    break;
    case NODE_OUTPUT_LIST:     check_output_list(child);     break;
    default: break;
    }
}

/* check_output_stmt():  print( ... )  (rule <output_stmt>). */
static void check_output_stmt(int node) {
    int child;
    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_OUTPUT_CONTENT) {
            check_output_content(child);
        } else if (currentTree->kind[child] == NODE_TERMINATOR) {
            check_terminator(child);
        }
    }
}

/* check_assign_op(): which assignment operator is it (=, +=, -=, *=, /=, %=,
 * ^=)? Returns its token and gives back its text for messages. */
static int check_assign_op(int node, const char **opLexemeOut) {
    int tokNode = currentTree->firstChild[node];
    if (tokNode >= 0 && currentTree->kind[tokNode] == NODE_TOKEN) {
        if (opLexemeOut != NULL) {
            *opLexemeOut = currentTree->lexeme[tokNode];
        }
        return currentTree->token[tokNode];
    }
    if (opLexemeOut != NULL) {
        *opLexemeOut = "=";
    }
    return TOKEN_ASSIGN;
}

/* compoundAssignToBinaryOp(): x += e is checked like x + e, so turn += into
 * the + row of the table (and -= into -, and so on). */
static SemBinaryOp compoundAssignToBinaryOp(int assignTok) {
    switch (assignTok) {
    case TOKEN_PLUS_ASSIGN:     return SEM_OP_ADD;
    case TOKEN_MINUS_ASSIGN:    return SEM_OP_SUB;
    case TOKEN_MULTIPLY_ASSIGN: return SEM_OP_MUL;
    case TOKEN_DIVIDE_ASSIGN:   return SEM_OP_DIV;
    case TOKEN_MODULO_ASSIGN:   return SEM_OP_MOD;
    case TOKEN_EXPONENT_ASSIGN: return SEM_OP_POW;
    default:                    return SEM_OP_COUNT;
    }
}

/*
 * check_assignment():  name op expression  (rule <assignment>).
 *   =           the value must fit the variable (integer may go into decimal).
 *   += -= ...   on a character, string or boolean: error (they take = only).
 *               on a vector: the right side must be a number; every element
 *               changes (ADR-003).
 *               on integer/decimal: "x op e" must be allowed, and its result
 *               must fit back into x. So  x /= 2  is an error for an integer
 *               x (the result is a decimal).
 * A compound assignment READS x first, so it can give the "used before
 * being assigned" warning.
 */
static void check_assignment(int node) {
    int child;
    int identNode = -1;
    int opNode = -1;
    int rhsNode = -1;
    const char *opLex = "=";
    int opTok = TOKEN_ASSIGN;
    int idx;
    EpsilonType targetType;
    EpsilonType rhsType;
    const char *name;
    int line;

    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_TOKEN && currentTree->token[child] == TOKEN_IDENTIFIER && identNode < 0) {
            identNode = child;
        } else if (currentTree->kind[child] == NODE_ASSIGN_OP) {
            opNode = child;
        } else if (currentTree->kind[child] == NODE_EXPRESSION) {
            rhsNode = child;
        } else if (currentTree->kind[child] == NODE_TERMINATOR) {
            check_terminator(child);
        }
    }
    if (identNode < 0 || opNode < 0 || rhsNode < 0) {
        return;
    }

    name = currentTree->lexeme[identNode];
    line = currentTree->line[identNode];
    opTok = check_assign_op(opNode, &opLex);
    idx = sym_lookup(name);

    if (idx < 0) {
        reportUndeclaredOnce(line, name);
        (void)check_expression(rhsNode);
        currentTree->dataType[identNode] = TYPE_ERROR;
        currentTree->symbolIndex[identNode] = -1;
        return;
    }

    targetType = symbolTable[idx].type;
    currentTree->dataType[identNode] = targetType;
    currentTree->symbolIndex[identNode] = idx;

    /* Compound assignment reads target before writing it (ADR-006) */
    if (opTok != TOKEN_ASSIGN) {
        if (!symbolTable[idx].initialized) {
            semanticWarning(line, "variable '%s' used before being assigned a value.", name);
        }
        sym_mark_used(idx);
    }

    rhsType = check_expression(rhsNode);

    if (opTok == TOKEN_ASSIGN) {
        char valTag[SEM_VALUE_MAX];
        if (!epsilon_can_assign(targetType, rhsType)) {
            /* The assignment is refused, so the variable keeps its old value
             * and nothing is logged. It still counts as "given a value" so one
             * mistake does not also cause a "used before assigned" warning. */
            semanticError(line, "cannot assign %s to %s variable '%s'.",
                          epsilon_type_name(rhsType), epsilon_type_name(targetType), name);
            symbolTable[idx].initialized = 1;
        } else {
            extractValueTag(rhsNode, rhsType, valTag, sizeof valTag);
            sym_update(idx, line, "ASSIGN", valTag);
        }
    } else if (targetType == TYPE_CHARACTER || targetType == TYPE_STRING || targetType == TYPE_BOOLEAN) {
        /* Chapter 3 p. 19 Rule 5: character, string, boolean take '=' only */
        semanticError(line, "operator '%s' cannot be applied to %s variable '%s'.",
                      opLex, epsilon_type_name(targetType), name);
    } else if (targetType == TYPE_VECTOR) {
        /* ADR-003: all 6 augmented ops broadcast numeric scalar across vector */
        if (rhsType != TYPE_ERROR && rhsType != TYPE_INTEGER && rhsType != TYPE_DECIMAL) {
            semanticError(line, "operator '%s' requires numeric operand for vector variable '%s', got %s.",
                          opLex, name, epsilon_type_name(rhsType));
            symbolTable[idx].initialized = 1;
        } else if ((opTok == TOKEN_DIVIDE_ASSIGN || opTok == TOKEN_MODULO_ASSIGN)
                   && rhsType != TYPE_ERROR && isConstantZero(rhsNode)) {
            semanticError(line, "division by zero.");
            symbolTable[idx].initialized = 1;
        } else {
            sym_update(idx, line, "COMPOUND", "<runtime>");
        }
    } else {
        /* Numeric scalar compound assignment: check (target op rhs) then canAssign(target, res).
         * Only an accepted statement is logged (see the "=" case above). */
        int accepted = 1;
        if (rhsType != TYPE_ERROR) {
            SemBinaryOp baseOp = compoundAssignToBinaryOp(opTok);
            EpsilonType resType = epsilon_binary_result_type(baseOp, targetType, rhsType);
            if (resType == TYPE_ERROR) {
                semanticError(line, "operator '%s' cannot be applied to %s and %s.",
                              opLex, epsilon_type_name(targetType), epsilon_type_name(rhsType));
                accepted = 0;
            } else if ((opTok == TOKEN_DIVIDE_ASSIGN || opTok == TOKEN_MODULO_ASSIGN)
                       && isConstantZero(rhsNode)) {
                semanticError(line, "division by zero.");
                accepted = 0;
            } else if (!epsilon_can_assign(targetType, resType)) {
                semanticError(line, "cannot assign %s to %s variable '%s'.",
                              epsilon_type_name(resType), epsilon_type_name(targetType), name);
                accepted = 0;
            }
        }
        if (accepted) {
            sym_update(idx, line, "COMPOUND", "<runtime>");
        } else {
            symbolTable[idx].initialized = 1;
        }
    }

    currentTree->dataType[node] = targetType;
    currentTree->symbolIndex[node] = idx;
}

/* check_block(): the statements between { and } of an if / elif / else /
 * while (rule <block>). There is no new scope: variables declared inside are
 * visible after it (ADR-002). */
static void check_block(int node) {
    int child;
    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_STATEMENT) {
            check_statement(child);
        }
    }
}

/* check_if():  if cond { } elif cond { } else { }  (rule <if_stmt>). Checks
 * each condition is boolean, then each block. */
static void check_if(int node) {
    int child;
    const char *activeKw = "if";

    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        int kind = currentTree->kind[child];
        if (kind == NODE_TOKEN && currentTree->token[child] == TOKEN_KEYWORD_IF) {
            activeKw = "if";
        } else if (kind == NODE_TOKEN && currentTree->token[child] == TOKEN_KEYWORD_ELIF) {
            activeKw = "elif";
        } else if (kind == NODE_CONDITION) {
            check_condition(child, activeKw);
        } else if (kind == NODE_BLOCK) {
            check_block(child);
        }
    }
}

/* check_while():  while cond { }  (rule <while_stmt>). */
static void check_while(int node) {
    int child;
    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_CONDITION) {
            check_condition(child, "while");
        } else if (currentTree->kind[child] == NODE_BLOCK) {
            check_block(child);
        }
    }
}

/* check_statement(): one statement. Look at what kind it is and send it to the
 * matching checker. A statement the parser marked as a syntax error cannot
 * reach here, so it is ignored. */
static void check_statement(int node) {
    int child = currentTree->firstChild[node];
    if (child < 0) {
        return;
    }
    switch (currentTree->kind[child]) {
    case NODE_DECLARATION: check_declaration(child); break;
    case NODE_ASSIGNMENT:  check_assignment(child);  break;
    case NODE_INPUT_STMT:  check_input(child);       break;
    case NODE_OUTPUT_STMT: check_output_stmt(child); break;
    case NODE_IF_STMT:     check_if(child);          break;
    case NODE_WHILE_STMT:  check_while(child);       break;
    case NODE_SYNTAX_ERROR:
    default:
        break;
    }
}

/* check_program(): the top of the walk. Checks every statement under the
 * root, in order. */
static void check_program(int root) {
    int child;
    for (child = currentTree->firstChild[root]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_STATEMENT) {
            check_statement(child);
        }
    }
}

/* checkUnusedVariables(): after the whole walk, warn about each variable that
 * was declared but never read. */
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

/* printSymbolTable(): the final symbol table, one row per variable. */
static void printSymbolTable(void) {
    char lineBuf[512];
    int i;

    emitOutput("=== SEMANTIC SYMBOL TABLE ===\n");
    emitOutput("Name                 | Type       | Value                          | DeclLine | Init | Used\n");
    emitOutput("---------------------+------------+--------------------------------+----------+------+-----\n");
    if (symbolCount == 0) {
        emitOutput("(empty)\n");
    } else {
        for (i = 0; i < symbolCount; i++) {
            snprintf(lineBuf, sizeof lineBuf,
                     "%-20s | %-10s | %-30.30s | %8d | %-4s | %-4s\n",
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

/* printSymbolChangeLog(): every change made to the symbol table, in order. */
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
        if (unlistedChangeCount > 0) {
            snprintf(lineBuf, sizeof lineBuf,
                     "(change log full: %d further changes are not listed)\n", unlistedChangeCount);
            emitOutput(lineBuf);
        }
    }
    emitOutput("\n");
}

/* printDiagnosticsAndSummary(): errors (sorted by line), then warnings, then
 * the verdict: accepted when there are 0 errors, rejected otherwise. */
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

/* epsilon_make_semantic_output_path(): build "<folder of the .epl>/Semantic
 * Output.txt". Returns 0, or -1 if the path does not fit. */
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

/*
 * epsilon_remove_stale_semantic_output(): delete an old "Semantic Output.txt"
 * next to the source file. The entry points call it before a run starts, so
 * when a later stage (lexer or parser) stops the run, the folder does not keep
 * a report that belongs to an earlier version of the program.
 */
void epsilon_remove_stale_semantic_output(const char *source_path) {
    char path[4096];
    if (epsilon_make_semantic_output_path(source_path, path, sizeof path) == 0) {
        remove(path);
    }
}

/*
 * epsilon_analyze_tree(): THE WHOLE STAGE. Called by the CLI and by
 * semantic_main.c.
 *   1. Clear the state and open Semantic Output.txt.
 *   2. Walk the tree (check_program).
 *   3. Warn about unused variables.
 *   4. Print the report.
 * Returns 0 (accepted), 1 (rejected, one or more errors), or -1 (bad tree or
 * the output file cannot be created).
 */
int epsilon_analyze_tree(EpsilonParseTree *tree, const char *output_path) {
    int totalErrors;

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
