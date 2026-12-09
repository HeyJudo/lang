/*
 * parser.h - what the rest of the program may ask of the parser: parse a
 * Symbol Table, and get the tree it kept in memory.
 */
#ifndef EPSILON_PARSER_H
#define EPSILON_PARSER_H

#include "epsilon/parse_tree.h"

/*
 * Parses a lexer-generated "Symbol Table.txt" and writes "Parse Tree.txt" next to it.
 * Also retains the full program's concrete parse tree in memory for Stage 3/4.
 * Returns:
 *   0  when the program is accepted (0 syntax errors)
 *   1  when the program is rejected (>= 1 syntax errors)
 *  -1  on I/O error (Parse Tree.txt not written)
 */
int epsilon_parse_file(const char *symbol_table_path);

/*
 * Returns the static parse tree populated by the most recent epsilon_parse_file() call.
 */
EpsilonParseTree *epsilon_get_parse_tree(void);

#endif
