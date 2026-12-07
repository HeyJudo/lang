#ifndef EPSILON_PARSER_H
#define EPSILON_PARSER_H

/*
 * Parses a lexer-generated "Symbol Table.txt" and writes "Parse Tree.txt" next to it.
 * Returns:
 *   0  when the program is accepted (0 syntax errors)
 *   1  when the program is rejected (>= 1 syntax errors)
 *  -1  on I/O error (Parse Tree.txt not written)
 */
int epsilon_parse_file(const char *symbol_table_path);

#endif
