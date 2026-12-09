/*
 * interpreter.h - Stage 4: run a program.
 *
 * The interpreter walks the parse tree the parser kept and the semantic
 * analyzer decorated (include/epsilon/parse_tree.h), and does what each
 * statement says: store values, print, read input, choose branches, repeat
 * loops. It does only that. It never re-checks the types (Stage 3 already did)
 * and never re-reads the source text (Stage 2 already did).
 *
 * Run it only after the semantic analyzer returned 0.
 *
 * Returns:
 *   0  the program ran to its end
 *   1  a RUNTIME ERROR stopped it (the message "Runtime error on line N: ..."
 *      was printed to stderr). Examples: division by zero, a vector index out
 *      of range, an input that is not a valid value for its variable, an
 *      integer that does not fit in 64 bits.
 *  -1  the tree cannot be run (missing, or not analyzed)
 */
#ifndef EPSILON_INTERPRETER_H
#define EPSILON_INTERPRETER_H

#include "epsilon/parse_tree.h"

int epsilon_run_tree(const EpsilonParseTree *tree);

#endif
