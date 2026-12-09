#ifndef EPSILON_LEXER_H
#define EPSILON_LEXER_H

#include <stddef.h>

int epsilon_make_symbol_table_path(const char *source_path, char *out, size_t out_size);

int epsilon_lex_file(const char *source_path);

#endif
