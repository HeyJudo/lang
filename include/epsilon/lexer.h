/*
 * lexer.h - what the rest of the program may ask of the lexer: lex a file,
 * and find out where the Symbol Table will be written.
 */
#ifndef EPSILON_LEXER_H
#define EPSILON_LEXER_H

#include <stddef.h>

/*
 * Builds "<folder-of-source>/Symbol Table.txt" into out.
 * Returns 0 on success, -1 if arguments are invalid or out_size is too small.
 */
int epsilon_make_symbol_table_path(const char *source_path, char *out, size_t out_size);

/*
 * Lexes an .epl source file and writes "Symbol Table.txt" next to it.
 * Returns:
 *   0  on success (0 lexical errors; Symbol Table.txt written)
 *   1  when lexical errors were found (Symbol Table.txt still written)
 *  -1  on invalid file type or I/O error (Symbol Table.txt not written)
 */
int epsilon_lex_file(const char *source_path);

#endif
