#ifndef EPSILON_PARSER_H
#define EPSILON_PARSER_H

#include "epsilon/parse_tree.h"

int epsilon_parse_file(const char *symbol_table_path);

EpsilonParseTree *epsilon_get_parse_tree(void);

#endif
