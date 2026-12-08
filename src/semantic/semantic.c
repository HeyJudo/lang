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
 * Symbol Table Lookup & Undeclared Tracking Helpers
 * ============================================================================ */

static int sym_lookup(const char *name) {
    int i;
    for (i = 0; i < symbolCount; i++) {
        if (strcmp(symbolTable[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void sym_mark_used(int idx) {
    if (idx >= 0 && idx < symbolCount) {
        symbolTable[idx].used = 1;
    }
}

static int is_undeclared_reported(const char *name) {
    int i;
    for (i = 0; i < undeclaredCount; i++) {
        if (strcmp(reportedUndeclared[i], name) == 0) {
            return 1;
        }
    }
    return 0;
}

static void mark_undeclared_reported(const char *name) {
    if (undeclaredCount >= SEM_MAX_UNDECLARED || is_undeclared_reported(name)) {
        return;
    }
    snprintf(reportedUndeclared[undeclaredCount], SEM_NAME_MAX, "%s", name);
    undeclaredCount++;
}

static void reportUndeclaredOnce(int line, const char *name) {
    if (!is_undeclared_reported(name)) {
        semanticError(line, "variable '%s' is not declared.", name);
        mark_undeclared_reported(name);
    }
}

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

static EpsilonType check_expression(int node);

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

static EpsilonType check_expression(int node) {
    int child = currentTree->firstChild[node];
    EpsilonType result = (child >= 0) ? check_or_expr(child) : TYPE_ERROR;
    currentTree->dataType[node] = result;
    return result;
}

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

static void recordSymbolChange(int line, const char *action, const char *name,
                               EpsilonType type, const char *beforeVal, const char *afterVal) {
    SymbolChange *sc;
    if (snapshotCount >= SEM_MAX_SNAPSHOTS) {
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

static int sym_insert(const char *name, EpsilonType type, int line,
                      int initialized, const char *initialValue) {
    int idx;
    if (symbolCount >= SEM_MAX_SYMBOLS) {
        semanticError(line, "symbol table capacity exceeded (%d variables).", SEM_MAX_SYMBOLS);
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

static void check_statement(int node);

static void check_terminator(int node) {
    /* Explicit no-op: line terminators carry no semantic action (Rubric #1). */
    (void)node;
}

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

static void check_string_output(int node) {
    int tokNode = currentTree->firstChild[node];
    if (tokNode >= 0) {
        currentTree->dataType[tokNode] = TYPE_STRING;
    }
    currentTree->dataType[node] = TYPE_STRING;
}

static void check_variable_output(int node) {
    int identNode = currentTree->firstChild[node];
    if (identNode >= 0) {
        int idx = lookupVariableForRead(identNode);
        currentTree->dataType[node] = (idx >= 0) ? symbolTable[idx].type : TYPE_ERROR;
        currentTree->symbolIndex[node] = idx;
    }
}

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

static void check_output_list(int node) {
    int child;
    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_EXPRESSION) {
            (void)check_expression(child);
        }
    }
}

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
            semanticError(line, "cannot assign %s to %s variable '%s'.",
                          epsilon_type_name(rhsType), epsilon_type_name(targetType), name);
        }
        extractValueTag(rhsNode, rhsType, valTag, sizeof valTag);
        sym_update(idx, line, "ASSIGN", valTag);
    } else if (targetType == TYPE_CHARACTER || targetType == TYPE_STRING || targetType == TYPE_BOOLEAN) {
        /* Chapter 3 p. 19 Rule 5: character, string, boolean take '=' only */
        semanticError(line, "operator '%s' cannot be applied to %s variable '%s'.",
                      opLex, epsilon_type_name(targetType), name);
    } else if (targetType == TYPE_VECTOR) {
        /* ADR-003: all 6 augmented ops broadcast numeric scalar across vector */
        if (rhsType != TYPE_ERROR && rhsType != TYPE_INTEGER && rhsType != TYPE_DECIMAL) {
            semanticError(line, "operator '%s' requires numeric operand for vector variable '%s', got %s.",
                          opLex, name, epsilon_type_name(rhsType));
        } else if ((opTok == TOKEN_DIVIDE_ASSIGN || opTok == TOKEN_MODULO_ASSIGN)
                   && rhsType != TYPE_ERROR && isConstantZero(rhsNode)) {
            semanticError(line, "division by zero.");
        }
        sym_update(idx, line, "COMPOUND", "<runtime>");
    } else {
        /* Numeric scalar compound assignment: check (target op rhs) then canAssign(target, res) */
        if (rhsType != TYPE_ERROR) {
            SemBinaryOp baseOp = compoundAssignToBinaryOp(opTok);
            EpsilonType resType = epsilon_binary_result_type(baseOp, targetType, rhsType);
            if (resType == TYPE_ERROR) {
                semanticError(line, "operator '%s' cannot be applied to %s and %s.",
                              opLex, epsilon_type_name(targetType), epsilon_type_name(rhsType));
            } else if ((opTok == TOKEN_DIVIDE_ASSIGN || opTok == TOKEN_MODULO_ASSIGN)
                       && isConstantZero(rhsNode)) {
                semanticError(line, "division by zero.");
            } else if (!epsilon_can_assign(targetType, resType)) {
                semanticError(line, "cannot assign %s to %s variable '%s'.",
                              epsilon_type_name(resType), epsilon_type_name(targetType), name);
            }
        }
        sym_update(idx, line, "COMPOUND", "<runtime>");
    }

    currentTree->dataType[node] = targetType;
    currentTree->symbolIndex[node] = idx;
}

static void check_block(int node) {
    int child;
    for (child = currentTree->firstChild[node]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_STATEMENT) {
            check_statement(child);
        }
    }
}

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

static void check_program(int root) {
    int child;
    for (child = currentTree->firstChild[root]; child >= 0; child = currentTree->nextSibling[child]) {
        if (currentTree->kind[child] == NODE_STATEMENT) {
            check_statement(child);
        }
    }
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
