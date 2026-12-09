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

#define RT_STRING_MAX      1024

#define RT_ARENA_DOUBLES   (1 << 20)

typedef struct {
    EpsilonType type;
    long long i;
    double d;
    int b;
    char c;
    const char *s;
    int slen;
    const double *v;
    int n;
} Value;

typedef struct {
    EpsilonType type;
    Value val;
    char str[RT_STRING_MAX];
    double *vec;
    int vecCap;
} Variable;

static Variable vars[EPSILON_MAX_SYMBOLS];

static const EpsilonParseTree *T;
static jmp_buf runtimeJump;
static int runFailed;

static double arena[RT_ARENA_DOUBLES];
static size_t arenaTop;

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

static int isToken(int node, int token) {
    return node >= 0 && T->kind[node] == NODE_TOKEN && T->token[node] == token;
}

static int variableIndex(int identNode) {
    int idx = T->symbolIndex[identNode];
    if (idx < 0 || idx >= EPSILON_MAX_SYMBOLS || vars[idx].type == TYPE_NONE) {
        runtimeError(T->line[identNode], "internal error: variable '%s' has no storage.",
                     T->lexeme[identNode]);
    }
    return idx;
}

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

static double toDouble(Value v) {
    return v.type == TYPE_INTEGER ? (double)v.i : v.d;
}

static Value defaultValue(EpsilonType type) {
    Value v = {0};
    v.type = type;
    if (type == TYPE_CHARACTER) {
        v.c = ' ';
    }
    return v;
}

static double decimalChecked(double d, int line) {
    if (isnan(d)) {
        runtimeError(line, "the result is not a number.");
    }
    if (isinf(d)) {
        runtimeError(line, "decimal result is too large.");
    }
    return d;
}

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
            memmove(var->str, v.s, (size_t)v.slen);
        }
        var->str[v.slen] = '\0';
        *dst = v;
        dst->s = var->str;
        break;
    case TYPE_VECTOR:
        if (v.n > var->vecCap) {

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
            return 0;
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
            r += y;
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

static Value arith(int tok, Value a, Value b, int line) {
    if (tok != TOKEN_DIVIDE && a.type == TYPE_INTEGER && b.type == TYPE_INTEGER) {
        return makeInteger(intOp(tok, a.i, b.i, line));
    }
    return makeDecimal(decimalOp(tok, toDouble(a), toDouble(b), line));
}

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

static int compareDoubles(const void *p, const void *q) {
    double x = *(const double *)p;
    double y = *(const double *)q;
    return (x > y) - (x < y);
}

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
                if (run > bestRun) {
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

static Value evalExpression(int node);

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
            size_t mark = arenaTop;
            data[k++] = toDouble(evalExpression(child));
            arenaTop = mark;
        }
    }
    return makeVector(data, count);
}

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

static Value evalIndexed(Value base, int indexNode, int line) {
    int child;
    int hasColon = 0;
    long long pos[2] = {0, 0};
    int found = 0;

    if (indexNode < 0) {
        return base;
    }
    for (child = T->firstChild[indexNode]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_EXPRESSION && found < 2) {
            pos[found++] = evalExpression(child).i;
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

static Value evalLiteralToken(int node) {
    Value v = {0};
    const char *text = T->lexeme[node];

    switch (T->token[node]) {
    case TOKEN_INTEGER_LITERAL:
        return makeInteger(strtoll(text, NULL, 10));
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

static Value evalPower(int node) {
    int first = T->firstChild[node];
    int opNode = T->nextSibling[first];
    Value left = evalPrimary(first);

    if (opNode < 0) {
        return left;
    }
    return arith(TOKEN_EXPONENT, left, evalPower(T->nextSibling[opNode]), T->line[opNode]);
}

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

static Value evalExpression(int node) {
    int child = T->firstChild[node];
    if (child < 0) {
        runtimeError(T->line[node], "internal error: empty expression.");
    }
    return evalOr(child);
}

static void printDecimal(double d) {
    char buf[40];
    if (d == 0.0) {
        d = 0.0;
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

static void readInputInto(int idx, int line) {
    char buf[RT_STRING_MAX + 2];
    char *text = buf;
    char *end;
    size_t len;
    Value v = {0};

    fflush(stdout);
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

static void execStatement(int node);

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

static void execInput(int node) {
    int child;
    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (isToken(child, TOKEN_IDENTIFIER)) {
            readInputInto(variableIndex(child), T->line[child]);
            return;
        }
    }
}

static int evalCondition(int node) {
    int exprNode = T->firstChild[node];
    size_t mark = arenaTop;
    int result = evalExpression(exprNode).b;
    arenaTop = mark;
    return result;
}

static void execBlock(int node) {
    int child;
    for (child = T->firstChild[node]; child >= 0; child = T->nextSibling[child]) {
        if (T->kind[child] == NODE_STATEMENT) {
            execStatement(child);
        }
    }
}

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

static void releaseVariables(void) {
    int k;
    for (k = 0; k < EPSILON_MAX_SYMBOLS; k++) {
        free(vars[k].vec);
    }
    memset(vars, 0, sizeof vars);
}

static int prepareVariables(void) {
    int node;
    for (node = 0; node < T->count; node++) {
        if (T->kind[node] == NODE_DECLARATOR) {
            int idx = T->symbolIndex[node];
            EpsilonType type = (EpsilonType)T->dataType[node];
            if (idx < 0 || idx >= EPSILON_MAX_SYMBOLS || type <= TYPE_NONE || type >= TYPE_ERROR) {
                return -1;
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

    fflush(stdout);
    releaseVariables();
    return runFailed ? 1 : 0;
}
