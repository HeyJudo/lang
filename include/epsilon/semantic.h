/*
 * semantic.h - what the rest of the program may ask of the semantic analyzer:
 * check a tree, and look up the fixed type tables.
 */
#ifndef EPSILON_SEMANTIC_H
#define EPSILON_SEMANTIC_H

#include "epsilon/parse_tree.h"
#include <stddef.h>

/* One number per binary operator: the row of the type table to look in. */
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

/* One number per unary operator (- and not). */
typedef enum {
    SEM_UNARY_NEG = 0,
    SEM_UNARY_NOT,
    SEM_UNARY_COUNT
} SemUnaryOp;

/*
 * Hardcoded Type Compatibility Table lookups (ADRs 003-007).
 * Return TYPE_ERROR when an operand combination is invalid.
 */
EpsilonType epsilon_binary_result_type(SemBinaryOp op, EpsilonType left, EpsilonType right);
EpsilonType epsilon_unary_result_type(SemUnaryOp op, EpsilonType operand);
int epsilon_can_assign(EpsilonType target, EpsilonType value);

/*
 * Builds "<folder-of-source>/Semantic Output.txt" into out.
 * Returns 0 on success, -1 if arguments are invalid or out_size is too small.
 */
int epsilon_make_semantic_output_path(const char *source_path, char *out, size_t out_size);

/*
 * Deletes an old "Semantic Output.txt" next to source_path (if there is one).
 * Call it before a run so a failed earlier stage leaves no stale report.
 */
void epsilon_remove_stale_semantic_output(const char *source_path);

/*
 * Performs static semantic analysis over the parser's retained parse tree,
 * decorating tree->dataType[] and tree->symbolIndex[], printing the report
 * to stdout, and writing "Semantic Output.txt" to output_path (when non-NULL).
 *
 * Returns:
 *   0  when the program is accepted (0 semantic errors; warnings allowed)
 *   1  when the program is rejected (>= 1 semantic errors)
 *  -1  on invalid input or I/O error
 */
int epsilon_analyze_tree(EpsilonParseTree *tree, const char *output_path);

#endif
