/*
 * interpreter.c - Stage 4: the tree-walking interpreter.
 *
 * WHAT THIS FILE DOES (and only this):
 *   It RUNS a program that the earlier stages already accepted. It walks the
 *   parse tree from the root, statement by statement, and carries out each
 *   one: declare variables, assign, read input, print, choose a branch
 *   (if / elif / else), repeat (while).
 *
 * WHAT IT DOES NOT DO:
 *   - It does not read source text or tokens (the lexer and parser did that).
 *   - It does not decide whether a type combination is allowed (the semantic
 *     analyzer did that; here a "+" on a string would simply never arrive).
 *   It does use two things the semantic analyzer left on the tree:
 *   symbolIndex[] (which variable an identifier is) and dataType[] on
 *   declarators (the declared type).
 *
 * HOW IT IS BUILT (same idea as semantic.c, which you may have read first):
 *   One function per grammar rule, each calling the functions of the rules
 *   inside it. semantic.c has check_expression / check_or_expr / ... and
 *   returns a TYPE; this file has evalExpression / evalOr / ... and returns a
 *   VALUE. A statement function (execAssignment, execWhile, ...) does the job
 *   of its rule. The expression rules stack from loosest to tightest:
 *       expression -> or -> and -> rel -> add -> mul -> unary -> power -> primary
 *   which is why * binds tighter than +, and + tighter than <.
 *
 * VALUES.
 *   A Value is a small struct: a type tag plus the field for that type. The
 *   six types are integer (64-bit), decimal (double), character, string,
 *   boolean and vector (a list of doubles). Strings and vectors are NOT
 *   copied around: a Value just points at the text or numbers that live in a
 *   variable, in the parse tree, or in the temporary arena below.
 *
 * VARIABLES.
 *   One flat global scope (ADR-002): an array indexed by the symbolIndex the
 *   semantic analyzer stored on each identifier node.
 *
 * RUNTIME ERRORS.
 *   Some mistakes cannot be seen before the program runs (dividing by a value
 *   that turns out to be zero, an index past the end of a vector, a typed
 *   input that is not a number). runtimeError() prints
 *       Runtime error on line N: <message>
 *   to stderr and jumps straight back to epsilon_run_tree() with setjmp /
 *   longjmp, so none of the deeply nested evaluation functions has to pass an
 *   error code up. The decisions behind the behaviour are in docs/decisions.md
 *   (ADR-008 to ADR-011).
 *
 * Fixed sizes, no surprises: the variable table and temporary arena are
 * static arrays; only the vectors stored in variables use malloc/free.
 */
#include "epsilon/interpreter.h"
#include "epsilon/token.h"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Sizes
 * ============================================================================ */

/* The longest string a variable can hold (typed input included). */
#define RT_STRING_MAX      1024
/* Room for the temporary vectors made while ONE statement runs
 * (vector literals and the sorted copy used by median / mode). */
#define RT_ARENA_DOUBLES   (1 << 20)

/* ============================================================================
 * Values and variables
 * ============================================================================ */

/*
 * VALUE: what an expression produces. Only the field that matches "type" is
 * meaningful. For a string, s points at the characters (NOT necessarily
 * ending in '\0'; use slen). For a vector, v points at n doubles.
 */
typedef struct {
    EpsilonType type;
    long long i;          /* TYPE_INTEGER   */
    double d;             /* TYPE_DECIMAL   */
    int b;                /* TYPE_BOOLEAN   */
    char c;               /* TYPE_CHARACTER */
    const char *s;        /* TYPE_STRING    */
    int slen;
    const double *v;      /* TYPE_VECTOR    */
    int n;
} Value;

/*
 * VARIABLE: one row of the variable table. "val" is the current value; for a
 * string it points at str[], for a vector at vec[], so the variable owns its
 * storage. vecCap is how many doubles vec[] can hold.
 */
typedef struct {
    EpsilonType type;
    Value val;
    char str[RT_STRING_MAX];
    double *vec;
    int vecCap;
} Variable;

static Variable vars[EPSILON_MAX_SYMBOLS];

/* ============================================================================
 * State of one run (reset by epsilon_run_tree)
 * ============================================================================ */

static const EpsilonParseTree *T;     /* the tree being run (read only)        */
static jmp_buf runtimeJump;           /* where runtimeError() jumps back to    */
static int runFailed;                 /* set by runtimeError() before it jumps */

/* The arena: a stack of doubles for temporary vectors. Every statement notes
 * arenaTop before it starts and puts it back when it ends, so memory is
 * reused and never leaks. */
static double arena[RT_ARENA_DOUBLES];
static size_t arenaTop;

/* ============================================================================
 * Runtime errors
 * ============================================================================ */

/* runtimeError(): report and stop the whole run. Never returns. Anything the
 * program printed so far is flushed first so the order on screen is right. */
static void runtimeError(int line, const char *format, ...) {
    va_list args;
    fflush(stdout);
    fprintf(stderr, "Runtime error on line %d: ", line);
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
    fflush(stderr);
    runFailed = 1;
    longjmp(runtimeJump, 1);
}

/* ============================================================================
 * Small helpers for reading the tree
 * ============================================================================ */

static int isToken(int node, int token) {
    return node >= 0 && T->kind[node] == NODE_TOKEN && T->token[node] == token;
}

/* The identifier node's variable number, or a stop if it was never set (the
 * program was not analyzed). */
static int variableIndex(int identNode) {
    int idx = T->symbolIndex[identNode];
    if (idx < 0 || idx >= EPSILON_MAX_SYMBOLS || vars[idx].type == TYPE_NONE) {
        runtimeError(T->line[identNode], "internal error: variable '%s' has no storage.",
                     T->lexeme[identNode]);
    }
    return idx;
}

/* The temporary arena: reserve n doubles. */
static double *arenaAlloc(size_t n, int line) {
    double *p;
    if (n > RT_ARENA_DOUBLES - arenaTop) {
        runtimeError(line, "vector too large for temporary storage (%d numbers at most).",
                     RT_ARENA_DOUBLES);
    }
    p = arena + arenaTop;
    arenaTop += n;
    return p;
}

/* ============================================================================
 * Making and converting values
 * ============================================================================ */

static Value makeInteger(long long i) {
    Value v = {0};
    v.type = TYPE_INTEGER;
    v.i = i;
    return v;
}

static Value makeDecimal(double d) {
    Value v = {0};
    v.type = TYPE_DECIMAL;
    v.d = d;
    return v;
}

static Value makeBoolean(int b) {
    Value v = {0};
    v.type = TYPE_BOOLEAN;
    v.b = b != 0;
    return v;
}

static Value makeVector(const double *data, int n) {
    Value v = {0};
    v.type = TYPE_VECTOR;
    v.v = data;
    v.n = n;
    return v;
}

/* toDouble(): an integer or decimal as a double (the "widening" of ADR-004). */
static double toDouble(Value v) {
    return v.type == TYPE_INTEGER ? (double)v.i : v.d;
}

/* The value a variable of this type has before anyone gives it one (ADR-006):
 * integer 0, decimal 0.0, character ' ', string "", boolean false, vector []. */
static Value defaultValue(EpsilonType type) {
    Value v = {0};
    v.type = type;
    if (type == TYPE_CHARACTER) {
        v.c = ' ';
    }
    return v;
}

/*
 * decimalChecked(): every decimal result goes through here. Arithmetic on
 * decimals can overflow to infinity or produce "not a number" (for example a
 * negative number to a fractional power); neither can be printed or compared
 * sensibly, so they stop the program.
 */
static double decimalChecked(double d, int line) {
    if (isnan(d)) {
        runtimeError(line, "the result is not a number.");
    }
    if (isinf(d)) {
        runtimeError(line, "decimal result is too large.");
    }
    return d;
}

/* ============================================================================
 * Storing into variables
 * ============================================================================ */

/*
 * storeValue(): put a value into variable idx, copying strings and vectors
 * into the variable's own storage. An integer may be stored in a decimal
 * variable (widening); anything else must match exactly. The semantic
 * analyzer guarantees this, so a mismatch is reported as an internal error.
 */
static void storeValue(int idx, Value v, int line) {
    Variable *var = &vars[idx];
    Value *dst = &var->val;

    if (var->type == TYPE_DECIMAL && v.type == TYPE_INTEGER) {
        v = makeDecimal((double)v.i);
    }
    if (v.type != var->type) {
        runtimeError(line, "internal error: cannot store %s in a %s variable.",
                     epsilon_type_name(v.type), epsilon_type_name(var->type));
    }

    switch (var->type) {
    case TYPE_STRING:
        if (v.slen >= RT_STRING_MAX) {
            runtimeError(line, "string is longer than %d characters.", RT_STRING_MAX - 1);
        }
        if (v.slen > 0) {
            memmove(var->str, v.s, (size_t)v.slen);   /* memmove: v.s may be var->str */
        }
        var->str[v.slen] = '\0';
        *dst = v;
        dst->s = var->str;
        break;
    case TYPE_VECTOR:
        if (v.n > var->vecCap) {
            /* Grow: copy into new memory first, then free the old (v.v could
             * point into the old memory when the program does v = v[]). */
            int newCap = v.n < 8 ? 8 : v.n;
            double *fresh = malloc((size_t)newCap * sizeof(double));
            if (fresh == NULL) {
                runtimeError(line, "out of memory for a vector of %d numbers.", v.n);
            }
            memcpy(fresh, v.v, (size_t)v.n * sizeof(double));
            free(var->vec);
            var->vec = fresh;
            var->vecCap = newCap;
        } else if (v.n > 0) {
            memmove(var->vec, v.v, (size_t)v.n * sizeof(double));
        }
        *dst = v;
        dst->v = var->vec;
        break;
    default:
        *dst = v;
        break;
    }
}

/* ============================================================================
 * Arithmetic (ADR-004)
 * ============================================================================ */

/* Checked 64-bit integer operations: stop instead of silently wrapping. */
static long long intAdd(long long a, long long b, int line) {
    if ((b > 0 && a > LLONG_MAX - b) || (b < 0 && a < LLONG_MIN - b)) {
        runtimeError(line, "integer overflow.");
    }
    return a + b;
}

static long long intSub(long long a, long long b, int line) {
    if ((b < 0 && a > LLONG_MAX + b) || (b > 0 && a < LLONG_MIN + b)) {
        runtimeError(line, "integer overflow.");
    }
    return a - b;
}

static long long intMul(long long a, long long b, int line) {
    if (a != 0 && b != 0) {
        if ((a == -1 && b == LLONG_MIN) || (b == -1 && a == LLONG_MIN)
            || (a > 0 ? (b > 0 ? a > LLONG_MAX / b : b < LLONG_MIN / a)
                      : (b > 0 ? a < LLONG_MIN / b : a < LLONG_MAX / b))) {
            runtimeError(line, "integer overflow.");
        }
    }
    return a * b;
}

/*
 * intOp(): integer (op) integer where the answer is an integer: + - * // % ^.
 * ("/" is not here: it always gives a decimal, see arith().)
 *   //  floor division: rounds toward minus infinity, so -7 // 2 = -4.
 *   %   remainder with the sign of the divisor, so -5 % 7 = 2 (ADR-004).
 *   ^   repeated multiplication; a negative exponent has no integer answer.
 */
static long long intOp(int tok, long long a, long long b, int line) {
    switch (tok) {
    case TOKEN_PLUS:     return intAdd(a, b, line);
    case TOKEN_MINUS:    return intSub(a, b, line);
    case TOKEN_MULTIPLY: return intMul(a, b, line);
    case TOKEN_FLOOR_DIVIDE: {
        long long q;
        if (b == 0) {
            runtimeError(line, "division by zero.");
        }
        if (a == LLONG_MIN && b == -1) {
            runtimeError(line, "integer overflow.");
        }
        q = a / b;
        if ((a % b != 0) && ((a < 0) != (b < 0))) {
            q--;
        }
        return q;
    }
    case TOKEN_MODULO: {
        long long r;
        if (b == 0) {
            runtimeError(line, "division by zero.");
        }
        if (b == -1) {
            return 0;               /* avoids LLONG_MIN % -1 */
        }
        r = a % b;
        if (r != 0 && ((r < 0) != (b < 0))) {
            r += b;
        }
        return r;
    }
    case TOKEN_EXPONENT: {
        long long result = 1;
        long long base = a;
        long long exp = b;
        if (exp < 0) {
            runtimeError(line, "an integer cannot be raised to a negative power "
                               "(use a decimal base, for example 2.0 ^ -1).");
        }
        while (exp > 0) {
            if (exp & 1) {
                result = intMul(result, base, line);
            }
            exp >>= 1;
            if (exp > 0) {
                base = intMul(base, base, line);
            }
        }
        return result;
    }
    default:
        runtimeError(line, "internal error: bad integer operator.");
    }
    return 0;
}

/* decimalOp(): the same operators on doubles. Also used for the element-wise
 * operations on a vector. */
static double decimalOp(int tok, double x, double y, int line) {
    double r = 0.0;
    switch (tok) {
    case TOKEN_PLUS:     r = x + y; break;
    case TOKEN_MINUS:    r = x - y; break;
    case TOKEN_MULTIPLY: r = x * y; break;
    case TOKEN_DIVIDE:
        if (y == 0.0) {
            runtimeError(line, "division by zero.");
        }
        r = x / y;
        break;
    case TOKEN_FLOOR_DIVIDE:
        if (y == 0.0) {
            runtimeError(line, "division by zero.");
        }
        r = floor(x / y);
        break;
    case TOKEN_MODULO:
        if (y == 0.0) {
            runtimeError(line, "division by zero.");
        }
        r = fmod(x, y);
        if (r != 0.0 && ((r < 0.0) != (y < 0.0))) {
            r += y;                 /* same sign rule as the integer % */
        }
        break;
    case TOKEN_EXPONENT:
        r = pow(x, y);
        break;
    default:
        runtimeError(line, "internal error: bad decimal operator.");
    }
    return decimalChecked(r, line);
}

/*
 * arith(): "a (op) b" for two numbers. The result type follows ADR-004:
 *   /          always a decimal
 *   + - * // % ^   an integer when both sides are integers, else a decimal
 */
static Value arith(int tok, Value a, Value b, int line) {
    if (tok != TOKEN_DIVIDE && a.type == TYPE_INTEGER && b.type == TYPE_INTEGER) {
        return makeInteger(intOp(tok, a.i, b.i, line));
    }
    return makeDecimal(decimalOp(tok, toDouble(a), toDouble(b), line));
}

/* ============================================================================
 * Comparing
 * ============================================================================ */

/* valuesEqual(): is a == b? Numbers compare by value (3 == 3.0 is true); the
 * other types must be the same type, which Stage 3 guaranteed. */
static int valuesEqual(Value a, Value b) {
    int k;
    if ((a.type == TYPE_INTEGER || a.type == TYPE_DECIMAL)
        && (b.type == TYPE_INTEGER || b.type == TYPE_DECIMAL)) {
        if (a.type == TYPE_INTEGER && b.type == TYPE_INTEGER) {
            return a.i == b.i;
        }
        return toDouble(a) == toDouble(b);
    }
    switch (a.type) {
    case TYPE_CHARACTER: return a.c == b.c;
    case TYPE_BOOLEAN:   return a.b == b.b;
    case TYPE_STRING:    return a.slen == b.slen && memcmp(a.s, b.s, (size_t)a.slen) == 0;
    case TYPE_VECTOR:
        if (a.n != b.n) {
            return 0;
        }
        for (k = 0; k < a.n; k++) {
            if (a.v[k] != b.v[k]) {
                return 0;
            }
        }
        return 1;
    default:
        return 0;
    }
}

/* compareValues(): evaluate one relational operator (< <= > >= == not=). */
static int compareValues(int tok, Value a, Value b) {
    if (tok == TOKEN_EQUAL) {
        return valuesEqual(a, b);
    }
    if (tok == TOKEN_NOT_EQUAL) {
        return !valuesEqual(a, b);
    }
    if (a.type == TYPE_INTEGER && b.type == TYPE_INTEGER) {
        switch (tok) {
        case TOKEN_LESS_THAN:             return a.i < b.i;
        case TOKEN_LESS_THAN_OR_EQUAL:    return a.i <= b.i;
        case TOKEN_GREATER_THAN:          return a.i > b.i;
        default:                          return a.i >= b.i;
        }
    }
    {
        double x = toDouble(a);
        double y = toDouble(b);
        switch (tok) {
        case TOKEN_LESS_THAN:             return x < y;
        case TOKEN_LESS_THAN_OR_EQUAL:    return x <= y;
        case TOKEN_GREATER_THAN:          return x > y;
        default:                          return x >= y;
        }
    }
}

/* ============================================================================
 * Statistics functions (mean, median, mode, variance)
 * ============================================================================ */

static int compareDoubles(const void *p, const void *q) {
    double x = *(const double *)p;
    double y = *(const double *)q;
    return (x > y) - (x < y);
}

/*
 * statistic(): the four built-in functions. Each needs at least one number.
 *   mean      the average.
 *   median    the middle number of the sorted list (the average of the two
 *             middle numbers when the count is even).
 *   mode      the most frequent number; on a tie, the smallest of them.
 *   variance  the POPULATION variance: the average squared distance from the
 *             mean (divide by n, not n - 1). See ADR-009.
 */
static double statistic(int fnToken, const char *fnName, Value vec, int line) {
    int n = vec.n;
    int k;
    double sum = 0.0;
    double mean;
    double *sorted;
    size_t mark;
    double result = 0.0;

    if (n == 0) {
        runtimeError(line, "%s of an empty vector.", fnName);
    }
    for (k = 0; k < n; k++) {
        sum += vec.v[k];
    }
    mean = sum / n;

    switch (fnToken) {
    case TOKEN_FUNCTION_MEAN:
        result = mean;
        break;
    case TOKEN_FUNCTION_VARIANCE: {
        double acc = 0.0;
        for (k = 0; k < n; k++) {
            double diff = vec.v[k] - mean;
            acc += diff * diff;
        }
        result = acc / n;
        break;
    }
    case TOKEN_FUNCTION_MEDIAN:
    case TOKEN_FUNCTION_MODE:
        mark = arenaTop;
        sorted = arenaAlloc((size_t)n, line);
        memcpy(sorted, vec.v, (size_t)n * sizeof(double));
        qsort(sorted, (size_t)n, sizeof(double), compareDoubles);
        if (fnToken == TOKEN_FUNCTION_MEDIAN) {
            result = (n % 2 == 1) ? sorted[n / 2] : (sorted[n / 2 - 1] + sorted[n / 2]) / 2.0;
        } else {
            int bestRun = 0;
            int run = 0;
            for (k = 0; k < n; k++) {
                run = (k > 0 && sorted[k] == sorted[k - 1]) ? run + 1 : 1;
                if (run > bestRun) {      /* strict ">" keeps the smallest on a tie */
                    bestRun = run;
                    result = sorted[k];
                }
            }
        }
        arenaTop = mark;
        break;
    default:
        runtimeError(line, "internal error: unknown function.");
    }
    return decimalChecked(result, line);
}

/* ============================================================================
 * Expressions (one function per grammar rule, tightest at the bottom)
 * ============================================================================ */

static Value evalExpression(int node);

/* evalVectorLit():  [e1, e2, ...]  Every element becomes a double. */
static Value evalVectorLit(int node) {
    int child;
    int count = 0;
    int k = 0;
    double *data;

    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_EXPRESSION) {
            count++;
        }
    }
    data = arenaAlloc((size_t)count, T->line[node]);
    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_EXPRESSION) {
            size_t mark = arenaTop;       /* release temporaries the element made */
            data[k++] = toDouble(evalExpression(child));
            arenaTop = mark;
        }
    }
    return makeVector(data, count);
}

/* evalFuncCall():  mean(v)  median(v)  mode(v)  variance(v)  -> decimal */
static Value evalFuncCall(int node) {
    int fn = T->firstChild[node];
    int child;
    Value arg;

    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_EXPRESSION) {
            break;
        }
    }
    if (fn < 0 || child < 0) {
        runtimeError(T->line[node], "internal error: malformed function call.");
    }
    arg = evalExpression(child);
    return makeDecimal(statistic(T->token[fn], T->lexeme[fn], arg, T->line[fn]));
}

/*
 * evalIndexed():  v[i]   v[a:b]   v[]   (ADR-003)
 *   v[i]    the i-th number (counting from 0) as a decimal.
 *   v[a:b]  a new vector of the numbers from position a up to, but NOT
 *           including, position b (ADR-010).
 *   v[]     the whole vector.
 * A position outside the vector is a runtime error.
 */
static Value evalIndexed(Value base, int indexNode, int line) {
    int child;
    int hasColon = 0;
    long long pos[2] = {0, 0};
    int found = 0;

    if (indexNode < 0) {
        return base;                                       /* v[] */
    }
    for (child = T->firstChild[indexNode]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_EXPRESSION && found < 2) {
            pos[found++] = evalExpression(child).i;        /* Stage 3: integer */
        } else if (isToken(child, TOKEN_COLON)) {
            hasColon = 1;
        }
    }

    if (!hasColon) {
        if (pos[0] < 0 || pos[0] >= base.n) {
            runtimeError(line, "vector index %lld is out of range (the vector has %d numbers).",
                         pos[0], base.n);
        }
        return makeDecimal(base.v[pos[0]]);
    }
    if (pos[0] < 0 || pos[1] > base.n || pos[0] > pos[1]) {
        runtimeError(line, "vector slice %lld:%lld is out of range (the vector has %d numbers).",
                     pos[0], pos[1], base.n);
    }
    return makeVector(base.v + pos[0], (int)(pos[1] - pos[0]));
}

/* evalLiteralToken(): the value of one literal token. A string or character
 * lexeme still has its quote marks, which are dropped here. */
static Value evalLiteralToken(int node) {
    Value v = {0};
    const char *text = T->lexeme[node];

    switch (T->token[node]) {
    case TOKEN_INTEGER_LITERAL:
        return makeInteger(strtoll(text, NULL, 10));       /* lexer checked the range */
    case TOKEN_DECIMAL_LITERAL:
        return makeDecimal(strtod(text, NULL));
    case TOKEN_CHARACTER_LITERAL:
        v.type = TYPE_CHARACTER;
        v.c = text[1];
        return v;
    case TOKEN_STRING_LITERAL:
        v.type = TYPE_STRING;
        v.s = text + 1;
        v.slen = (int)strlen(text) - 2;
        if (v.slen < 0) {
            v.slen = 0;
        }
        return v;
    case TOKEN_KEYWORD_TRUE:
        return makeBoolean(1);
    case TOKEN_KEYWORD_FALSE:
        return makeBoolean(0);
    default:
        runtimeError(T->line[node], "internal error: bad literal.");
    }
    return v;
}

/* evalPrimary(): a literal, a variable (with optional [ ]), a vector literal,
 * a function call, or ( expression ). */
static Value evalPrimary(int node) {
    int first = T->firstChild[node];

    if (first < 0) {
        runtimeError(T->line[node], "internal error: empty expression.");
    }
    if (T->kind[first] == NODE_VECTOR_LIT) {
        return evalVectorLit(first);
    }
    if (T->kind[first] == NODE_FUNC_CALL) {
        return evalFuncCall(first);
    }
    if (isToken(first, TOKEN_LEFT_PARENTHESIS)) {
        return evalExpression(T->nextSibling[first]);
    }
    if (isToken(first, TOKEN_IDENTIFIER)) {
        Value value = vars[variableIndex(first)].val;
        int bracket = T->nextSibling[first];
        if (isToken(bracket, TOKEN_LEFT_BRACKET)) {
            int inside = T->nextSibling[bracket];
            int indexNode = (inside >= 0 && T->kind[inside] == NODE_INDEX) ? inside : -1;
            return evalIndexed(value, indexNode, T->line[first]);
        }
        return value;
    }
    return evalLiteralToken(first);
}

/* evalPower():  primary ^ power  - nests to the right: 2 ^ 3 ^ 2 = 2 ^ 9. */
static Value evalPower(int node) {
    int first = T->firstChild[node];
    int opNode = T->nextSibling[first];
    Value left = evalPrimary(first);

    if (opNode < 0) {
        return left;
    }
    return arith(TOKEN_EXPONENT, left, evalPower(T->nextSibling[opNode]), T->line[opNode]);
}

/* evalUnary():  - x   or   not x   or just a power. */
static Value evalUnary(int node) {
    int first = T->firstChild[node];

    if (isToken(first, TOKEN_MINUS)) {
        Value operand = evalUnary(T->nextSibling[first]);
        if (operand.type == TYPE_INTEGER) {
            return makeInteger(intSub(0, operand.i, T->line[first]));
        }
        return makeDecimal(-operand.d);
    }
    if (isToken(first, TOKEN_KEYWORD_NOT)) {
        return makeBoolean(!evalUnary(T->nextSibling[first]).b);
    }
    return evalPower(first);
}

/* evalMul():  unary (( * | / | // | % ) unary)*  - left to right. */
static Value evalMul(int node) {
    int child = T->firstChild[node];
    Value left = evalUnary(child);

    for (child = T->nextSibling[child]; child >= 0; ) {
        int rightNode = T->nextSibling[child];
        left = arith(T->token[child], left, evalUnary(rightNode), T->line[child]);
        child = T->nextSibling[rightNode];
    }
    return left;
}

/* evalAdd():  mul (( + | - ) mul)*  - left to right. */
static Value evalAdd(int node) {
    int child = T->firstChild[node];
    Value left = evalMul(child);

    for (child = T->nextSibling[child]; child >= 0; ) {
        int rightNode = T->nextSibling[child];
        left = arith(T->token[child], left, evalMul(rightNode), T->line[child]);
        child = T->nextSibling[rightNode];
    }
    return left;
}

/*
 * evalRel():  add (relop add)*
 * A chain such as  0 <= x <= 100  means every neighbouring pair holds
 * (ADR-007 checked the types; here each pair is tested, and the chain stops at
 * the first pair that is false). Each operand is evaluated once.
 */
static Value evalRel(int node) {
    int child = T->firstChild[node];
    Value previous = evalAdd(child);
    int result = 1;

    child = T->nextSibling[child];
    if (child < 0) {
        return previous;
    }
    while (child >= 0) {
        int rightNode = T->nextSibling[child];
        Value right = evalAdd(rightNode);
        if (!compareValues(T->token[child], previous, right)) {
            result = 0;
            break;
        }
        previous = right;
        child = T->nextSibling[rightNode];
    }
    return makeBoolean(result);
}

/* evalAnd():  rel (and rel)*  - SHORT-CIRCUIT: stops at the first false, so
 * the later operands are not even evaluated (ADR-011). */
static Value evalAnd(int node) {
    int child = T->firstChild[node];
    Value left = evalRel(child);

    for (child = T->nextSibling[child]; child >= 0; ) {
        int rightNode = T->nextSibling[child];
        if (!left.b) {
            return left;
        }
        left = evalRel(rightNode);
        child = T->nextSibling[rightNode];
    }
    return left;
}

/* evalOr():  and (or and)*  - SHORT-CIRCUIT: stops at the first true. */
static Value evalOr(int node) {
    int child = T->firstChild[node];
    Value left = evalAnd(child);

    for (child = T->nextSibling[child]; child >= 0; ) {
        int rightNode = T->nextSibling[child];
        if (left.b) {
            return left;
        }
        left = evalAnd(rightNode);
        child = T->nextSibling[rightNode];
    }
    return left;
}

/* evalExpression(): the top of every expression. */
static Value evalExpression(int node) {
    int child = T->firstChild[node];
    if (child < 0) {
        runtimeError(T->line[node], "internal error: empty expression.");
    }
    return evalOr(child);
}

/* ============================================================================
 * Output
 * ============================================================================ */

/*
 * printValue(): how each type is shown by print.
 *   integer    123
 *   decimal    up to 15 significant digits, and always with a point: 3.0  2.5
 *   character  the character itself
 *   string     the text without its quotes
 *   boolean    true / false
 *   vector     [1.0, 2.5, 3.0]
 * (ADR-009.)
 */
static void printDecimal(double d) {
    char buf[40];
    if (d == 0.0) {
        d = 0.0;                         /* shows -0.0 as 0.0 */
    }
    snprintf(buf, sizeof buf, "%.15g", d);
    fputs(buf, stdout);
    if (strpbrk(buf, ".e") == NULL) {
        fputs(".0", stdout);
    }
}

static void printValue(Value v) {
    int k;
    switch (v.type) {
    case TYPE_INTEGER:
        printf("%lld", v.i);
        break;
    case TYPE_DECIMAL:
        printDecimal(v.d);
        break;
    case TYPE_CHARACTER:
        fputc(v.c, stdout);
        break;
    case TYPE_STRING:
        fwrite(v.s, 1, (size_t)v.slen, stdout);
        break;
    case TYPE_BOOLEAN:
        fputs(v.b ? "true" : "false", stdout);
        break;
    case TYPE_VECTOR:
        fputc('[', stdout);
        for (k = 0; k < v.n; k++) {
            if (k > 0) {
                fputs(", ", stdout);
            }
            printDecimal(v.v[k]);
        }
        fputc(']', stdout);
        break;
    default:
        break;
    }
}

/*
 * execOutput():  print( ... )
 * The parser builds one of four shapes for what is inside the parentheses;
 * all four print their items one after the other with NOTHING added between
 * them, then end the line (ADR-008). That is why the sample writes
 * print("Count: ", count) with the space inside the string.
 */
static void execOutput(int node) {
    int child;
    int content = -1;
    int shape;

    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_OUTPUT_CONTENT) {
            content = child;
        }
    }
    shape = (content >= 0) ? T->firstChild[content] : -1;
    if (shape < 0) {
        return;
    }

    switch (T->kind[shape]) {
    case NODE_STRING_OUTPUT:
        printValue(evalLiteralToken(T->firstChild[shape]));
        break;
    case NODE_VARIABLE_OUTPUT:
        printValue(vars[variableIndex(T->firstChild[shape])].val);
        break;
    case NODE_MIXED_OUTPUT:
        for (child = T->firstChild[shape]; child >= 0; child = T->nextSibling[child]) {
            if (isToken(child, TOKEN_STRING_LITERAL)) {
                printValue(evalLiteralToken(child));
            } else if (isToken(child, TOKEN_IDENTIFIER)) {
                printValue(vars[variableIndex(child)].val);
            }
        }
        break;
    case NODE_OUTPUT_LIST:
        for (child = T->firstChild[shape]; child >= 0; child = T->nextSibling[child]) {
            if (T->kind[child] == NODE_EXPRESSION) {
                size_t mark = arenaTop;
                printValue(evalExpression(child));
                arenaTop = mark;
            }
        }
        break;
    default:
        break;
    }
    fputc('\n', stdout);
}

/* ============================================================================
 * Input
 * ============================================================================ */

/*
 * readInputInto():  input(x)
 * Reads ONE line from standard input and converts it to the type of x:
 *   integer / decimal   the whole line must be a number (spaces around are fine)
 *   boolean             the word true or false
 *   character           exactly one character
 *   string              the whole line, without the line break
 * Anything else is a runtime error (ADR-008). There is no prompt: the program
 * prints one itself with print() if it wants one.
 */
static void readInputInto(int idx, int line) {
    char buf[RT_STRING_MAX + 2];
    char *text = buf;
    char *end;
    size_t len;
    Value v = {0};

    fflush(stdout);                      /* show a prompt before waiting */
    if (fgets(buf, sizeof buf, stdin) == NULL) {
        runtimeError(line, "no input is available.");
    }
    len = strlen(buf);
    if (len > 0 && buf[len - 1] == '\n') {
        buf[--len] = '\0';
    } else if (len > RT_STRING_MAX) {
        runtimeError(line, "the input line is longer than %d characters.", RT_STRING_MAX);
    }
    if (len > 0 && buf[len - 1] == '\r') {
        buf[--len] = '\0';
    }

    switch (vars[idx].type) {
    case TYPE_STRING:
        if (len >= RT_STRING_MAX) {
            runtimeError(line, "the input line is longer than %d characters.", RT_STRING_MAX - 1);
        }
        v.type = TYPE_STRING;
        v.s = buf;
        v.slen = (int)len;
        break;
    case TYPE_CHARACTER:
        if (len != 1) {
            runtimeError(line, "'%.40s' is not a single character.", buf);
        }
        v.type = TYPE_CHARACTER;
        v.c = buf[0];
        break;
    case TYPE_BOOLEAN:
        while (*text == ' ' || *text == '\t') {
            text++;
        }
        if (strncmp(text, "true", 4) == 0) {
            v = makeBoolean(1);
            end = text + 4;
        } else if (strncmp(text, "false", 5) == 0) {
            v = makeBoolean(0);
            end = text + 5;
        } else {
            runtimeError(line, "'%.40s' is not a boolean (type true or false).", buf);
            end = text;
        }
        while (*end == ' ' || *end == '\t') {
            end++;
        }
        if (*end != '\0') {
            runtimeError(line, "'%.40s' is not a boolean (type true or false).", buf);
        }
        break;
    case TYPE_INTEGER:
        errno = 0;
        v.i = strtoll(buf, &end, 10);
        if (end == buf) {
            runtimeError(line, "'%.40s' is not an integer.", buf);
        }
        while (*end == ' ' || *end == '\t') {
            end++;
        }
        if (*end != '\0') {
            runtimeError(line, "'%.40s' is not an integer.", buf);
        }
        if (errno == ERANGE) {
            runtimeError(line, "'%.40s' does not fit in a 64-bit integer.", buf);
        }
        v.type = TYPE_INTEGER;
        break;
    case TYPE_DECIMAL:
        /* strtod also accepts words like "inf" and "nan"; allow only digits,
         * signs, the point and an exponent. */
        for (text = buf; *text != '\0'; text++) {
            if (!((*text >= '0' && *text <= '9') || *text == '+' || *text == '-'
                  || *text == '.' || *text == 'e' || *text == 'E' || *text == ' ' || *text == '\t')) {
                runtimeError(line, "'%.40s' is not a decimal number.", buf);
            }
        }
        errno = 0;
        v.d = strtod(buf, &end);
        if (end == buf) {
            runtimeError(line, "'%.40s' is not a decimal number.", buf);
        }
        while (*end == ' ' || *end == '\t') {
            end++;
        }
        if (*end != '\0') {
            runtimeError(line, "'%.40s' is not a decimal number.", buf);
        }
        if (errno == ERANGE || !isfinite(v.d)) {
            runtimeError(line, "'%.40s' is out of range for a decimal.", buf);
        }
        v.type = TYPE_DECIMAL;
        break;
    default:
        runtimeError(line, "internal error: cannot read input into this type.");
    }
    storeValue(idx, v, line);
}

/* ============================================================================
 * Statements
 * ============================================================================ */

static void execStatement(int node);

/* assignOperatorToBinary(): += is "+", -= is "-", and so on. */
static int assignOperatorToBinary(int assignToken) {
    switch (assignToken) {
    case TOKEN_PLUS_ASSIGN:     return TOKEN_PLUS;
    case TOKEN_MINUS_ASSIGN:    return TOKEN_MINUS;
    case TOKEN_MULTIPLY_ASSIGN: return TOKEN_MULTIPLY;
    case TOKEN_DIVIDE_ASSIGN:   return TOKEN_DIVIDE;
    case TOKEN_MODULO_ASSIGN:   return TOKEN_MODULO;
    case TOKEN_EXPONENT_ASSIGN: return TOKEN_EXPONENT;
    default:                    return TOKEN_ERROR;
    }
}

/*
 * execAssignment():  name op expression
 *   =           store the value.
 *   += -= ...   on a number: name = name (op) value.
 *               on a vector: every element is changed the same way
 *               (element-wise broadcast, ADR-003). The vector is changed in
 *               place.
 */
static void execAssignment(int node) {
    int child;
    int identNode = -1;
    int opToken = TOKEN_ASSIGN;
    int rhsNode = -1;
    int idx;
    int line;
    Value rhs;

    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_TOKEN && T->token[child] == TOKEN_IDENTIFIER && identNode < 0) {
            identNode = child;
        } else if (T->kind[child] == NODE_ASSIGN_OP) {
            int tokNode = T->firstChild[child];
            opToken = (tokNode >= 0) ? T->token[tokNode] : TOKEN_ASSIGN;
        } else if (T->kind[child] == NODE_EXPRESSION) {
            rhsNode = child;
        }
    }
    if (identNode < 0 || rhsNode < 0) {
        runtimeError(T->line[node], "internal error: malformed assignment.");
    }
    idx = variableIndex(identNode);
    line = T->line[identNode];
    rhs = evalExpression(rhsNode);

    if (opToken == TOKEN_ASSIGN) {
        storeValue(idx, rhs, line);
        return;
    }
    if (vars[idx].type == TYPE_VECTOR) {
        int binary = assignOperatorToBinary(opToken);
        double scalar = toDouble(rhs);
        int k;
        for (k = 0; k < vars[idx].val.n; k++) {
            vars[idx].vec[k] = decimalOp(binary, vars[idx].vec[k], scalar, line);
        }
        return;
    }
    storeValue(idx, arith(assignOperatorToBinary(opToken), vars[idx].val, rhs, line), line);
}

/* execDeclaration():  type name [= expression] (, name [= expression])*
 * A declaration with no value sets the type's default (ADR-006). */
static void execDeclaration(int node) {
    int child;

    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_DECLARATOR) {
            int identNode = -1;
            int initNode = -1;
            int part;
            int idx;

            for (part = T->firstChild[child]; part >= 0; part = T->nextSibling[part]) {
                if (isToken(part, TOKEN_IDENTIFIER) && identNode < 0) {
                    identNode = part;
                } else if (T->kind[part] == NODE_EXPRESSION) {
                    initNode = part;
                }
            }
            if (identNode < 0) {
                continue;
            }
            idx = variableIndex(identNode);
            if (initNode >= 0) {
                storeValue(idx, evalExpression(initNode), T->line[identNode]);
            } else {
                storeValue(idx, defaultValue(vars[idx].type), T->line[identNode]);
            }
        }
    }
}

/* execInput():  input(name) */
static void execInput(int node) {
    int child;
    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (isToken(child, TOKEN_IDENTIFIER)) {
            readInputInto(variableIndex(child), T->line[child]);
            return;
        }
    }
}

/* evalCondition(): the boolean after if / elif / while. */
static int evalCondition(int node) {
    int exprNode = T->firstChild[node];
    size_t mark = arenaTop;
    int result = evalExpression(exprNode).b;
    arenaTop = mark;
    return result;
}

/* execBlock(): run the statements between { and } in order. No new scope
 * (ADR-002). */
static void execBlock(int node) {
    int child;
    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_STATEMENT) {
            execStatement(child);
        }
    }
}

/*
 * execIf():  if c { } elif c { } else { }
 * The children come in order: IF condition block, then any ELIF condition
 * block pairs, then an optional ELSE block. Conditions are evaluated from the
 * top and the FIRST true one runs its block; later conditions are not
 * evaluated. "pending" remembers the result of the condition just seen until
 * its block arrives (-1 means the block has no condition: the else).
 */
static void execIf(int node) {
    int child;
    int taken = 0;
    int pending = -1;

    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_CONDITION) {
            pending = taken ? 0 : evalCondition(child);
        } else if (T->kind[child] == NODE_BLOCK) {
            if (!taken && pending != 0) {
                execBlock(child);
                taken = 1;
            }
            pending = -1;
        }
    }
}

/* execWhile():  while c { }  - test, run the block, and test again. */
static void execWhile(int node) {
    int child;
    int condNode = -1;
    int blockNode = -1;

    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_CONDITION) {
            condNode = child;
        } else if (T->kind[child] == NODE_BLOCK) {
            blockNode = child;
        }
    }
    if (condNode < 0 || blockNode < 0) {
        runtimeError(T->line[node], "internal error: malformed while.");
    }
    while (evalCondition(condNode)) {
        execBlock(blockNode);
    }
}

/* execStatement(): look at what kind of statement it is and run it. The arena
 * is put back to where it was when the statement ends. */
static void execStatement(int node) {
    int child = T->firstChild[node];
    size_t mark = arenaTop;

    if (child < 0) {
        return;
    }
    switch (T->kind[child]) {
    case NODE_DECLARATION: execDeclaration(child); break;
    case NODE_ASSIGNMENT:  execAssignment(child);  break;
    case NODE_INPUT_STMT:  execInput(child);       break;
    case NODE_OUTPUT_STMT: execOutput(child);      break;
    case NODE_IF_STMT:     execIf(child);          break;
    case NODE_WHILE_STMT:  execWhile(child);       break;
    default:               break;
    }
    arenaTop = mark;
}

/* ============================================================================
 * Start and finish
 * ============================================================================ */

/* releaseVariables(): free every vector a variable allocated, and empty the
 * table so the next run starts clean. */
static void releaseVariables(void) {
    int k;
    for (k = 0; k < EPSILON_MAX_SYMBOLS; k++) {
        free(vars[k].vec);
    }
    memset(vars, 0, sizeof vars);
}

/*
 * prepareVariables(): give every declared variable its type and default
 * value BEFORE the program starts. Because the scope is flat and global
 * (ADR-002), a variable declared inside an if that never runs is still
 * visible afterwards, with its default value. The declarator nodes are found
 * by scanning the node arrays (a node is just a number from 0 to count - 1).
 */
static int prepareVariables(void) {
    int node;
    for (node = 0; node < T->count; node++) {
        if (T->kind[node] == NODE_DECLARATOR) {
            int idx = T->symbolIndex[node];
            EpsilonType type = (EpsilonType)T->dataType[node];
            if (idx < 0 || idx >= EPSILON_MAX_SYMBOLS || type <= TYPE_NONE || type >= TYPE_ERROR) {
                return -1;               /* the semantic analyzer did not run */
            }
            vars[idx].type = type;
            vars[idx].val = defaultValue(type);
            if (type == TYPE_STRING) {
                vars[idx].val.s = vars[idx].str;
            }
        }
    }
    return 0;
}

/* epsilon_run_tree(): run the program. See interpreter.h for the return
 * codes. */
int epsilon_run_tree(const EpsilonParseTree *tree) {
    int child;

    if (tree == NULL || tree->root < 0 || tree->root >= tree->count || tree->overflow) {
        fprintf(stderr, "Error: the parse tree is missing or incomplete; cannot run.\n");
        return -1;
    }
    T = tree;
    runFailed = 0;
    arenaTop = 0;
    releaseVariables();
    if (prepareVariables() != 0) {
        fprintf(stderr, "Error: the program was not analyzed; run the semantic analyzer first.\n");
        releaseVariables();
        return -1;
    }

    if (setjmp(runtimeJump) == 0) {
        for (child = T->firstChild[T->root]; child >= 0; child = T->nextSibling[child]) {
            if (T->kind[child] == NODE_STATEMENT) {
                execStatement(child);
            }
        }
    }
    /* If runtimeError() jumped back, setjmp returned 1 above and runFailed is set. */
    fflush(stdout);
    releaseVariables();
    return runFailed ? 1 : 0;
}
