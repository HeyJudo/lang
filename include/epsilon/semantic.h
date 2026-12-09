#ifndef EPSILON_SEMANTIC_H
#define EPSILON_SEMANTIC_H

#include "epsilon/parse_tree.h"
#include <stddef.h>

typedef enum {
    SEM_OP_ADD = 0,
    SEM_OP_SUB,
    SEM_OP_MUL,
    SEM_OP_DIV,
    SEM_OP_FLOORDIV,
    SEM_OP_MOD,
    SEM_OP_POW,
    SEM_OP_LT,
    SEM_OP_LE,
    SEM_OP_GT,
    SEM_OP_GE,
    SEM_OP_EQ,
    SEM_OP_NEQ,
    SEM_OP_AND,
    SEM_OP_OR,
    SEM_OP_COUNT
} SemBinaryOp;

typedef enum {
    SEM_UNARY_NEG = 0,
    SEM_UNARY_NOT,
    SEM_UNARY_COUNT
} SemUnaryOp;

EpsilonType epsilon_binary_result_type(SemBinaryOp op, EpsilonType left, EpsilonType right);
EpsilonType epsilon_unary_result_type(SemUnaryOp op, EpsilonType operand);
int epsilon_can_assign(EpsilonType target, EpsilonType value);

int epsilon_make_semantic_output_path(const char *source_path, char *out, size_t out_size);

void epsilon_remove_stale_semantic_output(const char *source_path);

int epsilon_analyze_tree(EpsilonParseTree *tree, const char *output_path);

#endif
